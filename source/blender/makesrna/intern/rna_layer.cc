/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "DNA_layer_types.h"

#include "ED_object.hh"
#include "ED_render.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh"

#ifdef RNA_RUNTIME

#  ifdef WITH_PYTHON
#    include "BPY_extern.hh"
#  endif

#  include "DNA_collection_types.h"
#  include "DNA_object_types.h"

#  include "RNA_access.hh"

#  include "BKE_context.hh"
#  include "BKE_global.hh"
#  include "BKE_idprop.hh"
#  include "BKE_layer.hh"
#  include "BKE_main.hh"
#  include "BKE_mesh.hh"
#  include "BKE_node.hh"
#  include "BKE_node_tree_update.hh"
#  include "BKE_scene.hh"

#  include "NOD_composite.hh"

#  include "BLI_listbase.hh"
#  include "BLI_string.hh"

#  include "DEG_depsgraph_build.hh"
#  include "DEG_depsgraph_query.hh"

#  include "RE_engine.h"

/***********************************/

namespace blender {

static PointerRNA rna_ViewLayer_active_layer_collection_get(PointerRNA *ptr)
{
  const Scene *scene = id_cast<const Scene *>(ptr->owner_id);
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  if (Main *bmain = ptr->owner_id->owner_bmain_for_write()) {
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  }
  LayerCollection *lc = BKE_view_layer_active_collection_get(view_layer);
  return RNA_pointer_create_with_parent(*ptr, RNA_LayerCollection, lc);
}

static void rna_ViewLayer_active_layer_collection_set(PointerRNA *ptr,
                                                      PointerRNA value,
                                                      ReportList * /*reports*/)
{
  const Scene *scene = id_cast<const Scene *>(ptr->owner_id);
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  LayerCollection *lc = static_cast<LayerCollection *>(value.data);
  if (Main *bmain = ptr->owner_id->owner_bmain_for_write()) {
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  }
  const int index = BKE_layer_collection_findindex(view_layer, lc);
  if (index != -1) {
    BKE_layer_collection_activate(view_layer, lc);
  }
}

static PointerRNA rna_LayerObjects_active_object_get(PointerRNA *ptr)
{
  const Scene *scene = id_cast<Scene *>(ptr->owner_id);
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  if (Main *bmain = ptr->owner_id->owner_bmain_for_write()) {
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  }
  return RNA_id_pointer_create(
      reinterpret_cast<ID *>(BKE_view_layer_active_object_get(view_layer)));
}

static void rna_LayerObjects_active_object_set(PointerRNA *ptr,
                                               PointerRNA value,
                                               ReportList *reports)
{
  const Scene *scene = id_cast<Scene *>(ptr->owner_id);
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  Main *bmain = ptr->owner_id->owner_bmain_for_write();
  if (!bmain) {
    return;
  }
  if (value) {
    Object *ob = static_cast<Object *>(value.data);
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
    Base *basact_test = BKE_view_layer_base_find(view_layer, ob);
    if (basact_test != nullptr) {
      view_layer->basact = basact_test;
    }
    else {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "ViewLayer '%s' does not contain object '%s'",
                  view_layer->name,
                  ob->id.name + 2);
    }
  }
  else {
    view_layer->basact = nullptr;
  }
}

size_t rna_ViewLayer_path_buffer_get(const ViewLayer *view_layer, MutableCStr r_rna_path)
{
  char name_esc[sizeof(view_layer->name) * 2];
  BLI_str_escape(name_esc, view_layer->name);

  return SNPRINTF_RLEN(r_rna_path, "view_layers[\"%s\"]", name_esc);
}

static std::optional<std::string> rna_ViewLayer_path(const PointerRNA *ptr)
{
  const ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  char rna_path[sizeof(view_layer->name) * 3];
  rna_ViewLayer_path_buffer_get(view_layer, rna_path);
  return rna_path;
}

static IDProperty **rna_ViewLayer_idprops(PointerRNA *ptr)
{
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  return &view_layer->id_properties;
}

static IDProperty **rna_ViewLayer_system_idprops(PointerRNA *ptr)
{
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  return &view_layer->system_properties;
}

static bool rna_LayerCollection_visible_get(LayerCollection *layer_collection, bContext *C)
{
  View3D *v3d = CTX_wm_view3d(C);

  if ((v3d == nullptr) || ((v3d->flag & V3D_LOCAL_COLLECTIONS) == 0)) {
    return (layer_collection->runtime_flag & LAYER_COLLECTION_VISIBLE_VIEW_LAYER) != 0;
  }

  if (v3d->local_collections_uid & layer_collection->local_collections_bits) {
    return (layer_collection->runtime_flag & LAYER_COLLECTION_HIDE_VIEWPORT) == 0;
  }

  return false;
}

static void rna_ViewLayer_update_render_passes(ID *id, Main *bmain)
{
  Scene *scene = id_cast<Scene *>(id);
  BKE_ntree_update_tag_id_changed(bmain, &scene->id);
  BKE_ntree_update(*bmain);

  RenderEngineType *engine_type = RE_engines_find(scene->r.engine);
  if (engine_type->update_render_passes) {
    RenderEngine *engine = RE_engine_create(engine_type);
    if (engine) {
      for (ViewLayer &view_layer : scene->view_layers) {
        BKE_view_layer_verify_aov(engine, scene, &view_layer);
      }
    }
    RE_engine_free(engine);
    engine = nullptr;
  }
}

static PointerRNA rna_ViewLayer_objects_get(CollectionPropertyIterator *iter)
{
  ListBaseIterator *internal = &iter->internal.listbase;

  /* we are actually iterating a ObjectBase list */
  Base *base = reinterpret_cast<Base *>(internal->link);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(base->object));
}

static bool rna_ViewLayer_objects_selected_skip(CollectionPropertyIterator *iter, void * /*data*/)
{
  ListBaseIterator *internal = &iter->internal.listbase;
  Base *base = reinterpret_cast<Base *>(internal->link);

  if ((base->flag & BASE_SELECTED) != 0) {
    return false;
  }

  return true;
};

static PointerRNA rna_ViewLayer_depsgraph_get(PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  if (GS(id->name) == ID_SCE) {
    Scene *scene = id_cast<Scene *>(id);
    ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
    Depsgraph *depsgraph = BKE_scene_get_depsgraph(scene, view_layer);
    return RNA_pointer_create_with_parent(*ptr, RNA_Depsgraph, depsgraph);
  }
  return {};
}

static void rna_ViewLayer_remove_aov(ViewLayer *view_layer, ReportList *reports, ViewLayerAOV *aov)
{
  if (BLI_findindex(&view_layer->aovs, aov) == -1) {
    BKE_reportf(reports, RPT_ERROR, "AOV not found in view-layer '%s'", view_layer->name);
    return;
  }
  BKE_view_layer_remove_aov(view_layer, aov);
}

static void rna_LayerObjects_selected_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  rna_iterator_listbase_begin(
      iter, ptr, BKE_view_layer_object_bases_get(view_layer), rna_ViewLayer_objects_selected_skip);
}

static void rna_ViewLayer_update_tagged(ID *id_ptr,
                                        ViewLayer *view_layer,
                                        Main *bmain,
                                        ReportList *reports)
{
  Scene *scene = id_cast<Scene *>(id_ptr);
  Depsgraph *depsgraph = BKE_scene_ensure_depsgraph(bmain, scene, view_layer);

  if (DEG_is_evaluating(depsgraph)) {
    BKE_report(reports, RPT_ERROR, "Dependency graph update requested during evaluation");
    return;
  }

#  ifdef WITH_PYTHON
  /* Allow drivers to be evaluated */
  BPy_BEGIN_ALLOW_THREADS;
#  endif

  /* NOTE: This is similar to CTX_data_depsgraph_pointer(). Ideally such access would be
   * de-duplicated across all possible cases, but for now this is safest and easiest way to go.
   *
   * The reason for this is that it's possible to have Python operator which asks view layer to
   * be updated. After re-do of such operator view layer's dependency graph will not be marked
   * as active. */
  DEG_make_active(depsgraph);
  BKE_scene_graph_update_tagged(depsgraph, bmain);

#  ifdef WITH_PYTHON
  BPy_END_ALLOW_THREADS;
#  endif
}

static void rna_ObjectBase_select_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Base *base = static_cast<Base *>(ptr->data);
  short mode = (base->flag & BASE_SELECTED) ? ed::object::BA_SELECT : ed::object::BA_DESELECT;
  ed::object::base_select(base, ed::object::eObjectSelect_Mode(mode));
}

static void rna_ObjectBase_hide_viewport_update(bContext *C, PointerRNA * /*ptr*/)
{
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_need_resync_tag(view_layer);
  DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);
  WM_event_add_notifier(C, NC_SCENE | ND_OB_SELECT, scene);
}

static void rna_LayerCollection_name_get(PointerRNA *ptr, char *value)
{
  ID *id = id_cast<ID *>((static_cast<LayerCollection *>(ptr->data))->collection);
  strcpy(value, id->name + 2);
}

int rna_LayerCollection_name_length(PointerRNA *ptr)
{
  ID *id = id_cast<ID *>((static_cast<LayerCollection *>(ptr->data))->collection);
  return strlen(id->name + 2);
}

static void rna_LayerCollection_flag_set(PointerRNA *ptr,
                                         const bool value,
                                         const eLayerCollection_Flag flag)
{
  LayerCollection *layer_collection = static_cast<LayerCollection *>(ptr->data);
  Collection *collection = layer_collection->collection;

  if (collection->flag & COLLECTION_IS_MASTER) {
    return;
  }

  if (value) {
    layer_collection->flag |= flag;
  }
  else {
    layer_collection->flag &= ~flag;
  }
}

static void rna_LayerCollection_exclude_set(PointerRNA *ptr, bool value)
{
  rna_LayerCollection_flag_set(ptr, value, LAYER_COLLECTION_EXCLUDE);
}

static void rna_LayerCollection_holdout_set(PointerRNA *ptr, bool value)
{
  rna_LayerCollection_flag_set(ptr, value, LAYER_COLLECTION_HOLDOUT);
}

static void rna_LayerCollection_indirect_only_set(PointerRNA *ptr, bool value)
{
  rna_LayerCollection_flag_set(ptr, value, LAYER_COLLECTION_INDIRECT_ONLY);
}

static void rna_LayerCollection_hide_viewport_set(PointerRNA *ptr, bool value)
{
  rna_LayerCollection_flag_set(ptr, value, LAYER_COLLECTION_HIDE);
}

static void rna_LayerCollection_exclude_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  LayerCollection *lc = static_cast<LayerCollection *>(ptr->data);
  ViewLayer *view_layer = BKE_view_layer_find_from_collection(scene, lc);

  /* Set/Unset it recursively to match the behavior of excluding via the menu or shortcuts. */
  const bool exclude = (lc->flag & LAYER_COLLECTION_EXCLUDE) != 0;
  BKE_layer_collection_set_flag(lc, LAYER_COLLECTION_EXCLUDE, exclude);

  BKE_view_layer_need_resync_tag(view_layer);

  DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);
  if (!exclude) {
    /* We need to update animation of objects added back to the scene through enabling this view
     * layer. */
    FOREACH_OBJECT_BEGIN (bmain, scene, view_layer, ob) {
      DEG_id_tag_update(&ob->id, ID_RECALC_ANIMATION);
    }
    FOREACH_OBJECT_END;
  }

  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_SCENE | ND_LAYER_CONTENT, nullptr);
  if (exclude) {
    ed::object::base_active_refresh(bmain, scene, view_layer);
  }
}

static void rna_LayerCollection_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  LayerCollection *lc = static_cast<LayerCollection *>(ptr->data);
  ViewLayer *view_layer = BKE_view_layer_find_from_collection(scene, lc);

  BKE_view_layer_need_resync_tag(view_layer);

  DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);

  WM_main_add_notifier(NC_SCENE | ND_LAYER_CONTENT, nullptr);
  WM_main_add_notifier(NC_IMAGE | ND_LAYER_CONTENT, nullptr);
}

static bool rna_LayerCollection_has_objects(LayerCollection *lc)
{
  return (lc->runtime_flag & LAYER_COLLECTION_HAS_OBJECTS) != 0;
}

static bool rna_LayerCollection_has_selected_objects(LayerCollection *lc,
                                                     Main *bmain,
                                                     ViewLayer *view_layer)
{
  for (Scene &scene : bmain->scenes) {
    for (ViewLayer &scene_view_layer : scene.view_layers) {
      if (&scene_view_layer == view_layer) {
        return BKE_layer_collection_has_selected_objects(*bmain, &scene, view_layer, lc);
      }
    }
  }
  return false;
}

void rna_LayerCollection_children_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  LayerCollection *lc = static_cast<LayerCollection *>(ptr->data);
  ViewLayer *view_layer = BKE_view_layer_find_from_collection(scene, lc);
  if (Main *bmain = ptr->owner_id->owner_bmain_for_write()) {
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  }
  rna_iterator_listbase_begin(iter, ptr, &lc->layer_collections, nullptr);
}

static bool rna_LayerCollection_children_lookupint(PointerRNA *ptr, int key, PointerRNA *r_ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  LayerCollection *lc = static_cast<LayerCollection *>(ptr->data);
  /* TODO: replace by using RNA ancestors. */
  ViewLayer *view_layer = BKE_view_layer_find_from_collection(scene, lc);
  if (Main *bmain = ptr->owner_id->owner_bmain_for_write()) {
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  }
  LayerCollection *child = static_cast<LayerCollection *>(
      BLI_findlink(&lc->layer_collections, key));
  if (!child) {
    return false;
  }
  rna_pointer_create_with_ancestors(*ptr, RNA_LayerCollection, child, *r_ptr);
  return true;
}

static bool rna_LayerCollection_children_lookupstring(PointerRNA *ptr,
                                                      const char *key,
                                                      PointerRNA *r_ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  LayerCollection *lc = static_cast<LayerCollection *>(ptr->data);
  /* TODO: replace by using RNA ancestors. */
  ViewLayer *view_layer = BKE_view_layer_find_from_collection(scene, lc);
  if (Main *bmain = ptr->owner_id->owner_bmain_for_write()) {
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  }
  for (LayerCollection &child : lc->layer_collections) {
    if (STREQ(child.collection->id.name + 2, key)) {
      rna_pointer_create_with_ancestors(*ptr, RNA_LayerCollection, &child, *r_ptr);
      return true;
    }
  }
  return false;
}

}  // namespace blender

#else

namespace blender {

static void rna_def_layer_collection(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LayerCollection");
  srna.label("Layer Collection").description("Layer collection").icon(ICON_OUTLINER_COLLECTION);

  srna.add_pointer("collection")
      .never_null()
      .editable(false)
      .animatable(false)
      .struct_type("Collection")
      .label("Collection")
      .description("Collection this layer collection is wrapping");

  srna.add_string("name")
      .sdna("collection->id.name")
      .editable(false)
      .animatable(false)
      .label("Name")
      .description("Name of this layer collection (same as its collection one)")
      .funcs("rna_LayerCollection_name_get", "rna_LayerCollection_name_length")
      .name_property();

  srna.add_collection("children")
      .sdna("layer_collections")
      .struct_type("LayerCollection")
      .label("Children")
      .description("Layer collection children")
      .funcs("rna_LayerCollection_children_begin",
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             "rna_LayerCollection_children_lookupint",
             "rna_LayerCollection_children_lookupstring");

  /* Restriction flags. */
  srna.add_bool("exclude")
      .sdna("flag", LAYER_COLLECTION_EXCLUDE)
      .funcs(nullptr, "rna_LayerCollection_exclude_set")
      .animatable(false)
      .label("Exclude from View Layer")
      .description("Exclude from view layer")
      .icon(ICON_CHECKBOX_HLT, -1)
      .update(NC_SCENE | ND_LAYER, "rna_LayerCollection_exclude_update");

  srna.add_bool("holdout")
      .sdna("flag", LAYER_COLLECTION_HOLDOUT)
      .funcs(nullptr, "rna_LayerCollection_holdout_set")
      .animatable(false)
      .icon(ICON_HOLDOUT_OFF, 1)
      .label("Holdout")
      .description("Mask out objects in collection from view layer")
      .update(NC_SCENE | ND_LAYER, "rna_LayerCollection_update");

  srna.add_bool("indirect_only")
      .sdna("flag", LAYER_COLLECTION_INDIRECT_ONLY)
      .funcs(nullptr, "rna_LayerCollection_indirect_only_set")
      .animatable(false)
      .icon(ICON_INDIRECT_ONLY_OFF, 1)
      .label("Indirect Only")
      .description(
          "Objects in collection only contribute indirectly (through shadows and reflections) "
          "in the view layer")
      .update(NC_SCENE | ND_LAYER, "rna_LayerCollection_update");

  srna.add_bool("hide_viewport")
      .sdna("flag", LAYER_COLLECTION_HIDE)
      .funcs(nullptr, "rna_LayerCollection_hide_viewport_set")
      .overridable_library()
      .icon(ICON_HIDE_OFF, -1)
      .label("Hide in Viewport")
      .description("Temporarily hide in viewport")
      .update(NC_SCENE | ND_LAYER_CONTENT, "rna_LayerCollection_update");

  rna::FunctionBuilder func = srna.add_function("visible_get", "rna_LayerCollection_visible_get");
  func.description(
          "Whether this collection is visible, take into account the "
          "collection parent and the viewport")
      .use_context();
  func.add_bool("result").label("").function_return();

  /* Run-time flags. */
  srna.add_bool("is_visible")
      .sdna("runtime_flag", LAYER_COLLECTION_VISIBLE_VIEW_LAYER)
      .editable(false)
      .label("Visible")
      .description(
          "Whether this collection is visible for the view layer, take into "
          "account the collection parent");

  func = srna.add_function("has_objects", "rna_LayerCollection_has_objects");
  func.description("");
  func.add_bool("result").label("").function_return();

  func = srna.add_function("has_selected_objects", "rna_LayerCollection_has_selected_objects");
  func.use_main().description("");
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("")
      .description("View layer the layer collection belongs to")
      .required();
  func.add_bool("result").label("").function_return();
}

static void rna_def_layer_objects(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("LayerObjects");
  rna::StructBuilder srna = rna::add_struct(brna, "LayerObjects");
  srna.sdna("ViewLayer").label("Layer Objects").description("Collections of objects");

  srna.add_pointer("active")
      .struct_type("Object")
      .funcs("rna_LayerObjects_active_object_get", "rna_LayerObjects_active_object_set")
      .editable()
      .never_unlink()
      .label("Active Object")
      .description("Active object for this layer")
      /* Could call: `ed::object::base_activate(C, view_layer->basact);`
       * but would be a bad level call and it seems the notifier is enough */
      .update(NC_SCENE | ND_OB_ACTIVE);

  srna.add_collection("selected")
      .sdna("object_bases")
      .struct_type("Object")
      .funcs("rna_LayerObjects_selected_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_ViewLayer_objects_get")
      .label("Selected Objects")
      .description("All the selected objects of this layer");
}

static void rna_def_object_base(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ObjectBase");
  srna.sdna("Base")
      .label("Object Base")
      .description("An object instance in a View Layer (currently never exposed in Python API)")
      .icon(ICON_OBJECT_DATA);

  srna.add_pointer("object").sdna("object").label("Object").description(
      "Object this base links to");

  srna.add_bool("select")
      .sdna("flag", BASE_SELECTED)
      .label("Select")
      .description("Object base selection state")
      .update(NC_OBJECT | ND_DRAW, "rna_ObjectBase_select_update");

  srna.add_bool("hide_viewport")
      .sdna("flag", BASE_HIDDEN)
      .library_editable()
      .no_deg_update() /* The update callback does tagging. */
      .overridable_library()
      .icon(ICON_HIDE_OFF, -1)
      .label("Hide in Viewport")
      .description("Temporarily hide in viewport")
      .context_update()
      .update(NC_OBJECT | ND_DRAW, "rna_ObjectBase_hide_viewport_update");
}

void RNA_def_view_layer(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "ViewLayer");
  srna.label("View Layer")
      .description("View layer")
      .icon(ICON_RENDER_RESULT)
      .path_func("rna_ViewLayer_path")
      .idprops_func("rna_ViewLayer_idprops")
      .system_idprops_func("rna_ViewLayer_system_idprops");

  rna_def_view_layer_common(brna, srna, true);

  rna::FunctionBuilder func = srna.add_function("update_render_passes",
                                                "rna_ViewLayer_update_render_passes");
  func.description("Requery the enabled render passes from the render engine")
      .use_self_id()
      .use_main()
      .no_self();

  srna.add_pointer("layer_collection")
      .struct_type("LayerCollection")
      .sdna("layer_collections.first_")
      .never_null()
      .label("Layer Collection")
      .description(
          "Root of collections hierarchy of this view layer, "
          "its 'collection' pointer property is the same as the scene's master collection");

  srna.add_pointer("active_layer_collection")
      .struct_type("LayerCollection")
      .funcs("rna_ViewLayer_active_layer_collection_get",
             "rna_ViewLayer_active_layer_collection_set")
      .editable()
      .never_null()
      .label("Active Layer Collection")
      .description("Active layer collection in this view layer's hierarchy")
      .update(NC_SCENE | ND_LAYER);

  prop = srna.add_collection("objects")
             .sdna("object_bases")
             .struct_type("Object")
             .funcs(nullptr, nullptr, nullptr, "rna_ViewLayer_objects_get")
             .label("Objects")
             .description("All the objects in this layer");
  rna_def_layer_objects(brna, prop);

  /* layer options */
  srna.add_bool("use")
      .sdna("flag", VIEW_LAYER_RENDER)
      .label("Enabled")
      .description("Enable or disable rendering of this View Layer")
      .update(NC_SCENE | ND_LAYER);

  /* Cached flag indicating if any Collection in this ViewLayer has an Exporter set. */
  srna.add_bool("has_export_collections")
      .editable(false)
      .sdna("flag", VIEW_LAYER_HAS_EXPORT_COLLECTIONS)
      .label("Has export collections")
      .description("At least one Collection in this View Layer has an exporter");

  srna.add_bool("use_freestyle")
      .sdna("flag", VIEW_LAYER_FREESTYLE)
      .label("Freestyle")
      .description("Render stylized strokes in this Layer")
      .update(NC_SCENE | ND_LAYER);

  /* Freestyle */
  rna_def_freestyle_settings(brna);

  srna.add_pointer("freestyle_settings")
      .never_null()
      .sdna("freestyle_config")
      .struct_type("FreestyleSettings")
      .label("Freestyle Settings");

  /* Grease Pencil */
  srna.add_bool("use_pass_grease_pencil")
      .sdna("grease_pencil_flags", GREASE_PENCIL_AS_SEPARATE_PASS)
      .label("Grease Pencil")
      .description("Deliver Grease Pencil render result in a separate pass")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");

  /* debug update routine */
  func = srna.add_function("update", "rna_ViewLayer_update_tagged");
  func.use_self_id().use_main().use_reports().description(
      "Update data tagged to be updated from previous access to data or operators");

  /* Dependency Graph */
  prop = srna.add_pointer("depsgraph")
             .struct_type("Depsgraph")
             .override_no_comparison()
             .label("Dependency Graph")
             .description("Dependencies in the scene data")
             .funcs("rna_ViewLayer_depsgraph_get")
             .hide_from_ui_workaround();

  /* Nested Data. */
  /* *** Non-Animated *** */
  RNA_define_animate_sdna(false);
  rna_def_layer_collection(brna);
  rna_def_object_base(brna);
  RNA_define_animate_sdna(true);
  /* *** Animated *** */
}

}  // namespace blender

#endif
