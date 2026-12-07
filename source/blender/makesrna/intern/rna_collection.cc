/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "BKE_file_handler.hh"

#include "DNA_collection_types.h"

#include "BLI_path_utils.hh"
#include "BLI_utildefines.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

namespace blender {

const EnumPropertyItem rna_enum_collection_color_items[] = {
    {COLLECTION_COLOR_NONE, "NONE", ICON_X, "None", "Assign no color tag to the collection"},
    {COLLECTION_COLOR_01, "COLOR_01", ICON_COLLECTION_COLOR_01, "Color 01", ""},
    {COLLECTION_COLOR_02, "COLOR_02", ICON_COLLECTION_COLOR_02, "Color 02", ""},
    {COLLECTION_COLOR_03, "COLOR_03", ICON_COLLECTION_COLOR_03, "Color 03", ""},
    {COLLECTION_COLOR_04, "COLOR_04", ICON_COLLECTION_COLOR_04, "Color 04", ""},
    {COLLECTION_COLOR_05, "COLOR_05", ICON_COLLECTION_COLOR_05, "Color 05", ""},
    {COLLECTION_COLOR_06, "COLOR_06", ICON_COLLECTION_COLOR_06, "Color 06", ""},
    {COLLECTION_COLOR_07, "COLOR_07", ICON_COLLECTION_COLOR_07, "Color 07", ""},
    {COLLECTION_COLOR_08, "COLOR_08", ICON_COLLECTION_COLOR_08, "Color 08", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
/* Minus 1 for NONE & 1 for the nullptr sentinel. */
BLI_STATIC_ASSERT(ARRAY_SIZE(rna_enum_collection_color_items) - 2 == COLLECTION_COLOR_TOT,
                  "Collection color total is an invalid size");

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <string>

#  include <fmt/format.h>

#  include "DNA_object_types.h"
#  include "DNA_scene_types.h"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"
#  include "DEG_depsgraph_query.hh"

#  include "BLI_listbase.hh"

#  include "BKE_collection.hh"
#  include "BKE_global.hh"
#  include "BKE_idprop.hh"
#  include "BKE_layer.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_library.hh"
#  include "BKE_report.hh"

#  include "BLT_translation.hh"

#  include "WM_api.hh"

#  include "RNA_access.hh"

namespace blender {

static void rna_Collection_all_objects_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Collection *collection = static_cast<Collection *>(ptr->data);
  ListBaseT<Base> collection_objects = BKE_collection_object_cache_get(collection);
  rna_iterator_listbase_begin(iter, ptr, &collection_objects, nullptr);
}

static PointerRNA rna_Collection_all_objects_get(CollectionPropertyIterator *iter)
{
  ListBaseIterator *internal = &iter->internal.listbase;

  /* we are actually iterating a ObjectBase list, so override get */
  Base *base = reinterpret_cast<Base *>(internal->link);
  return RNA_id_pointer_create(&base->object->id);
}

static void rna_Collection_objects_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Collection *collection = static_cast<Collection *>(ptr->data);
  rna_iterator_listbase_begin(iter, ptr, &collection->gobject, nullptr);
}

static PointerRNA rna_Collection_objects_get(CollectionPropertyIterator *iter)
{
  ListBaseIterator *internal = &iter->internal.listbase;

  /* we are actually iterating a ObjectBase list, so override get */
  CollectionObject *cob = reinterpret_cast<CollectionObject *>(internal->link);
  return RNA_id_pointer_create(&cob->ob->id);
}

static bool rna_collection_objects_edit_check(Collection *collection,
                                              ReportList *reports,
                                              Object *object)
{
  if (!DEG_is_original(collection)) {
    BKE_reportf(
        reports, RPT_ERROR, "Collection '%s' is not an original ID", collection->id.name + 2);
    return false;
  }
  if (!DEG_is_original(object)) {
    BKE_reportf(reports, RPT_ERROR, "Collection '%s' is not an original ID", object->id.name + 2);
    return false;
  }

  std::string reason;
  if (!BKE_collection_is_content_editable(collection, &reason)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Could not (un)link the object '%s'. %s",
                object->id.name + 2,
                reason.c_str());
    return false;
  }

  return true;
}

static void rna_Collection_objects_link(Collection *collection,
                                        Main *bmain,
                                        ReportList *reports,
                                        Object *object)
{
  if (!rna_collection_objects_edit_check(collection, reports, object)) {
    return;
  }
  if (!BKE_collection_object_add(bmain, collection, object)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Object '%s' already in collection '%s'",
                object->id.name + 2,
                collection->id.name + 2);
    return;
  }

  DEG_id_tag_update(&collection->id, ID_RECALC_SYNC_TO_EVAL);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, &object->id);
}

static void rna_Collection_objects_unlink(Collection *collection,
                                          Main *bmain,
                                          ReportList *reports,
                                          Object *object)
{
  if (!rna_collection_objects_edit_check(collection, reports, object)) {
    return;
  }
  if (!BKE_collection_object_remove(bmain, collection, object, false)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Object '%s' not in collection '%s'",
                object->id.name + 2,
                collection->id.name + 2);
    return;
  }

  DEG_id_tag_update(&collection->id, ID_RECALC_SYNC_TO_EVAL);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, &object->id);
}

static bool rna_Collection_objects_override_apply(Main *bmain,
                                                  RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  PointerRNA *ptr_item_dst = &rnaapply_ctx.ptr_item_dst;
  PointerRNA *ptr_item_src = &rnaapply_ctx.ptr_item_src;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert_msg(opop->operation == LIBOVERRIDE_OP_REPLACE,
                 "Unsupported RNA override operation on collections' objects");
  UNUSED_VARS_NDEBUG(opop);

  Collection *coll_dst = id_cast<Collection *>(ptr_dst->owner_id);

  if (!ptr_item_dst->has_type() || !ptr_item_src->has_type()) {
    // BLI_assert_msg(0, "invalid source or destination object.");
    return false;
  }

  Object *ob_dst = static_cast<Object *>(ptr_item_dst->data);
  Object *ob_src = static_cast<Object *>(ptr_item_src->data);

  if (ob_src == ob_dst) {
    return true;
  }

  if (!BKE_collection_object_replace(bmain, coll_dst, ob_dst, ob_src)) {
    BLI_assert_msg(0, "Could not find destination object in destination collection!");
    return false;
  }

  if (bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }
  return true;
}

static void rna_Collection_children_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Collection *collection = static_cast<Collection *>(ptr->data);
  rna_iterator_listbase_begin(iter, ptr, &collection->children, nullptr);
}

static PointerRNA rna_Collection_children_get(CollectionPropertyIterator *iter)
{
  ListBaseIterator *internal = &iter->internal.listbase;

  /* we are actually iterating a CollectionChild list, so override get */
  CollectionChild *child = reinterpret_cast<CollectionChild *>(internal->link);
  return RNA_id_pointer_create(&child->collection->id);
}

static bool rna_collection_children_edit_check(Collection *collection,
                                               ReportList *reports,
                                               Collection *child)
{
  if (!DEG_is_original(collection)) {
    BKE_reportf(
        reports, RPT_ERROR, "Collection '%s' is not an original ID", collection->id.name + 2);
    return false;
  }
  if (!DEG_is_original(child)) {
    BKE_reportf(reports, RPT_ERROR, "Collection '%s' is not an original ID", child->id.name + 2);
    return false;
  }

  std::string reason;
  if (!BKE_collection_is_content_editable(collection, &reason)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Could not (un)link the collection '%s'. %s",
                child->id.name + 2,
                reason.c_str());
    return false;
  }
  return true;
}

static void rna_Collection_children_link(Collection *collection,
                                         Main *bmain,
                                         ReportList *reports,
                                         Collection *child)
{
  if (!rna_collection_children_edit_check(collection, reports, child)) {
    return;
  }
  if (!BKE_collection_child_add(bmain, collection, child)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Collection '%s' already in collection '%s'",
                child->id.name + 2,
                collection->id.name + 2);
    return;
  }

  DEG_id_tag_update(&collection->id, ID_RECALC_SYNC_TO_EVAL);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, &child->id);
}

static void rna_Collection_children_unlink(Collection *collection,
                                           Main *bmain,
                                           ReportList *reports,
                                           Collection *child)
{
  if (!rna_collection_children_edit_check(collection, reports, child)) {
    return;
  }
  if (!BKE_collection_child_remove(bmain, collection, child)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Collection '%s' not in collection '%s'",
                child->id.name + 2,
                collection->id.name + 2);
    return;
  }

  DEG_id_tag_update(&collection->id, ID_RECALC_SYNC_TO_EVAL);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, &child->id);
}

static bool rna_Collection_children_override_apply(Main *bmain,
                                                   RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  PointerRNA *ptr_item_dst = &rnaapply_ctx.ptr_item_dst;
  PointerRNA *ptr_item_src = &rnaapply_ctx.ptr_item_src;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert_msg(opop->operation == LIBOVERRIDE_OP_REPLACE,
                 "Unsupported RNA override operation on collections' children");
  UNUSED_VARS_NDEBUG(opop);

  Collection *coll_dst = id_cast<Collection *>(ptr_dst->owner_id);

  if (!ptr_item_dst->has_type() || !ptr_item_src->has_type()) {
    /* This can happen when reference and overrides differ, just ignore then. */
    return false;
  }

  Collection *subcoll_dst = static_cast<Collection *>(ptr_item_dst->data);
  Collection *subcoll_src = static_cast<Collection *>(ptr_item_src->data);

  CollectionChild *collchild_dst = static_cast<CollectionChild *>(
      BLI_findptr(&coll_dst->children, subcoll_dst, offsetof(CollectionChild, collection)));

  if (collchild_dst == nullptr) {
    BLI_assert_msg(0, "Could not find destination sub-collection in destination collection!");
    return false;
  }

  /* XXX TODO: We most certainly rather want to have a 'swap object pointer in collection'
   * util in BKE_collection. This is only temp quick dirty test! */
  id_us_min(&collchild_dst->collection->id);
  collchild_dst->collection = subcoll_src;
  id_us_plus(&collchild_dst->collection->id);

  BKE_collection_object_cache_free(bmain, coll_dst, bmain ? 0 : LIB_ID_CREATE_NO_DEG_TAG);
  if (bmain) {
    BKE_main_collection_sync(bmain);
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }
  return true;
}

static void rna_Collection_flag_set(PointerRNA *ptr, const bool value, const eCollection_Flag flag)
{
  Collection *collection = static_cast<Collection *>(ptr->data);

  if (collection->flag & COLLECTION_IS_MASTER) {
    return;
  }

  if (value) {
    collection->flag |= flag;
  }
  else {
    collection->flag &= ~flag;
  }
}

static void rna_Collection_hide_select_set(PointerRNA *ptr, bool value)
{
  rna_Collection_flag_set(ptr, value, COLLECTION_HIDE_SELECT);
}

static void rna_Collection_hide_viewport_set(PointerRNA *ptr, bool value)
{
  rna_Collection_flag_set(ptr, value, COLLECTION_HIDE_VIEWPORT);
}

static void rna_Collection_hide_render_set(PointerRNA *ptr, bool value)
{
  rna_Collection_flag_set(ptr, value, COLLECTION_HIDE_RENDER);
}

static void rna_Collection_flag_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Collection *collection = static_cast<Collection *>(ptr->data);
  BKE_collection_object_cache_free(bmain, collection, 0);
  BKE_main_collection_sync(bmain);

  DEG_id_tag_update(&collection->id, ID_RECALC_SYNC_TO_EVAL);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_SCENE | ND_OB_SELECT, scene);
}

static int rna_Collection_color_tag_get(PointerRNA *ptr)
{
  Collection *collection = static_cast<Collection *>(ptr->data);

  return collection->color_tag;
}

static void rna_Collection_color_tag_set(PointerRNA *ptr, int value)
{
  Collection *collection = static_cast<Collection *>(ptr->data);

  if (collection->flag & COLLECTION_IS_MASTER) {
    return;
  }

  collection->color_tag = CollectionColorTag(value);
}

static void rna_Collection_color_tag_update(Main * /*bmain*/, Scene *scene, PointerRNA * /*ptr*/)
{
  WM_main_add_notifier(NC_SCENE | ND_LAYER_CONTENT, scene);
}

static void rna_Collection_instance_offset_update(Main * /*bmain*/,
                                                  Scene * /*scene*/,
                                                  PointerRNA *ptr)
{
  Collection *collection = static_cast<Collection *>(ptr->data);
  DEG_id_tag_update(&collection->id, ID_RECALC_GEOMETRY);
}

static std::optional<std::string> rna_CollectionLightLinking_path(const PointerRNA *ptr)
{
  Collection *collection = id_cast<Collection *>(ptr->owner_id);
  CollectionLightLinking *collection_light_linking = static_cast<CollectionLightLinking *>(
      ptr->data);

  int counter;

  counter = 0;
  for (CollectionObject &collection_object : collection->gobject) {
    if (&collection_object.light_linking == collection_light_linking) {
      return fmt::format("collection_objects[{}].light_linking", counter);
    }
    ++counter;
  }

  counter = 0;
  for (CollectionChild &collection_child : collection->children) {
    if (&collection_child.light_linking == collection_light_linking) {
      return fmt::format("collection_children[{}].light_linking", counter);
    }
    ++counter;
  }

  return "..";
}

static void rna_CollectionLightLinking_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  /* The light linking collection comes from the collection. It does not have shading component,
   * but is collected to objects via hierarchy component. Tagging its hierarchy for update will
   * lead the objects which use the collection to update its shading. */
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_HIERARCHY);

  /* Tag relations for update so that an updated state of light sets is calculated. */
  DEG_relations_tag_update(bmain);
}

static void rna_Collection_sort_index_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Collection *collection = id_cast<Collection *>(ptr->owner_id);
  if (collection != nullptr) {
    DEG_id_tag_update(&collection->id, ID_RECALC_SYNC_TO_EVAL | ID_RECALC_HIERARCHY);
    DEG_relations_tag_update(bmain);
    WM_main_add_notifier(NC_SCENE | ND_LAYER, nullptr);
  }
}

static PointerRNA rna_CollectionImport_archive_library_get(PointerRNA *ptr)
{
  const CollectionImport *data = reinterpret_cast<CollectionImport *>(ptr->data);
  return RNA_pointer_create_discrete(ptr->owner_id, RNA_Library, data->runtime->archive_library);
}

static PointerRNA rna_CollectionImport_import_properties_get(PointerRNA *ptr)
{
  const CollectionImport *data = reinterpret_cast<CollectionImport *>(ptr->data);

  /* If the File Handler or Operator is missing, we allow the data to be accessible
   * as generic ID properties. */
  blender::bke::FileHandlerType *fh = blender::bke::file_handler_find(data->fh_idname);
  if (!fh) {
    return RNA_pointer_create_discrete(
        ptr->owner_id, RNA_IDPropertyWrapPtr, data->import_properties);
  }

  wmOperatorType *ot = WM_operatortype_find(fh->import_operator, false);
  if (!ot) {
    return RNA_pointer_create_discrete(
        ptr->owner_id, RNA_IDPropertyWrapPtr, data->import_properties);
  }

  return RNA_pointer_create_discrete(ptr->owner_id, ot->srna, data->import_properties);
}

static void rna_CollectionExport_name_set(PointerRNA *ptr, const char *value)
{
  CollectionExport *data = reinterpret_cast<CollectionExport *>(ptr->data);
  BKE_collection_exporter_name_set(nullptr, data, value);
}

static CollectionExport *rna_CollectionExport_new(Collection *collection,
                                                  ReportList *reports,
                                                  int type,
                                                  const char *name)
{
  bke::FileHandlerType *fh = nullptr;
  Span<std::unique_ptr<bke::FileHandlerType>> types = bke::file_handlers();
  if (types.index_range().contains(type)) {
    fh = types[type].get();
  }
  if (fh) {
    CollectionExport *exporter = BKE_collection_exporter_add(
        collection, fh->idname, name ? const_cast<char *>(name) : fh->label);

    WM_main_add_notifier(NC_SCENE, nullptr);
    return exporter;
  }
  else {
    BKE_reportf(reports, RPT_ERROR, "File handler not found");
    return nullptr;
  }
}

static void rna_CollectionExport_remove(Collection *collection, CollectionExport *exporter)
{
  BKE_collection_exporter_remove(collection, exporter);
  WM_main_add_notifier(NC_SCENE, nullptr);
}

static void rna_CollectionExport_move(Collection *collection,
                                      ReportList *reports,
                                      const int from,
                                      const int to)
{
  if (!BKE_collection_exporter_move(collection, from, to)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Could not move collection exporter from index '%d' to '%d'",
                from,
                to);
    return;
  }

  WM_main_add_notifier(NC_SCENE, nullptr);
}

static const EnumPropertyItem *rna_CollectionExport_type_itemf(bContext * /*C*/,
                                                               PointerRNA * /*ptr*/,
                                                               PropertyRNA * /*prop*/,
                                                               bool *r_free)
{
  EnumPropertyItem *item = nullptr, item_tmp = {0};
  int totitem = 0;
  Span<std::unique_ptr<bke::FileHandlerType>> types = bke::file_handlers();

  for (const int i : types.index_range()) {
    bke::FileHandlerType *fh = types[i].get();
    if (WM_operatortype_find(fh->export_operator, true)) {
      item_tmp.value = i;
      item_tmp.identifier = fh->idname;
      item_tmp.name = fh->label;

      RNA_enum_item_add(&item, &totitem, &item_tmp);
    }
  }

  if (totitem == 0) {
    *r_free = false;
    return rna_enum_dummy_NULL_items;
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static PointerRNA rna_CollectionExport_export_properties_get(PointerRNA *ptr)
{
  const CollectionExport *data = reinterpret_cast<CollectionExport *>(ptr->data);

  /* If the File Handler or Operator is missing, we allow the data to be accessible
   * as generic ID properties. */
  bke::FileHandlerType *fh = bke::file_handler_find(data->fh_idname);
  if (!fh) {
    return RNA_pointer_create_discrete(
        ptr->owner_id, RNA_IDPropertyWrapPtr, data->export_properties);
  }

  wmOperatorType *ot = WM_operatortype_find(fh->export_operator, false);
  if (!ot) {
    return RNA_pointer_create_discrete(
        ptr->owner_id, RNA_IDPropertyWrapPtr, data->export_properties);
  }

  return RNA_pointer_create_discrete(ptr->owner_id, ot->srna, data->export_properties);
}

static const char *rna_CollectionImport_filepath_value_from_idprop(CollectionImport *data)
{
  if (IDProperty *group = data->import_properties) {
    IDProperty *filepath_prop = IDP_GetPropertyFromGroup(group, "filepath");
    if (filepath_prop && filepath_prop->type == IDP_STRING) {
      return IDP_string_get(filepath_prop);
    }
  }
  return nullptr;
}

static void rna_CollectionImport_filepath_get(PointerRNA *ptr, char *value)
{
  CollectionImport *data = reinterpret_cast<CollectionImport *>(ptr->data);
  const char *value_src = rna_CollectionImport_filepath_value_from_idprop(data);
  strcpy(value, value_src ? value_src : "");
}
static int rna_CollectionImport_filepath_length(PointerRNA *ptr)
{
  CollectionImport *data = reinterpret_cast<CollectionImport *>(ptr->data);
  const char *value_src = rna_CollectionImport_filepath_value_from_idprop(data);
  return value_src ? strlen(value_src) : 0;
}
static void rna_CollectionImport_filepath_set(PointerRNA *ptr, const char *value)
{
  CollectionImport *data = reinterpret_cast<CollectionImport *>(ptr->data);
  if (!data->import_properties) {
    IDPropertyTemplate val{};
    data->import_properties = IDP_New(IDP_GROUP, &val, "import_properties");
  }
  IDProperty *group = data->import_properties;
  /* By convention all exporters are expected to have a `filepath` property.
   * See #WM_operator_properties_filesel. */
  const char *prop_id = "filepath";
  const size_t value_maxsize = FILE_MAX;
  IDProperty *prop = IDP_GetPropertyFromGroup(group, prop_id);
  if (prop && prop->type != IDP_STRING) {
    IDP_FreeFromGroup(group, prop);
    prop = nullptr;
  }
  if (prop == nullptr) {
    prop = IDP_NewStringMaxSize(value, value_maxsize, prop_id);
    IDP_AddToGroup(group, prop);
  }
  else {
    IDP_AssignStringMaxSize(prop, value, value_maxsize);
  }
}
static int rna_CollectionImport_filepath_is_editable(const PointerRNA *ptr, const char **r_info)
{
  CollectionImport *data = ptr->data_as<CollectionImport>();

  if (data->runtime && data->runtime->archive_library) {
    *r_info = N_("Path of imported external data cannot be edited");
    return 0;
  }
  return int(PROP_EDITABLE);
}

static const char *rna_CollectionExport_filepath_value_from_idprop(CollectionExport *data)
{
  if (IDProperty *group = data->export_properties) {
    IDProperty *filepath_prop = IDP_GetPropertyFromGroup(group, "filepath");
    if (filepath_prop && filepath_prop->type == IDP_STRING) {
      return IDP_string_get(filepath_prop);
    }
  }
  return nullptr;
}

static void rna_CollectionExport_filepath_get(PointerRNA *ptr, char *value)
{
  CollectionExport *data = reinterpret_cast<CollectionExport *>(ptr->data);
  const char *value_src = rna_CollectionExport_filepath_value_from_idprop(data);
  strcpy(value, value_src ? value_src : "");
}
static int rna_CollectionExport_filepath_length(PointerRNA *ptr)
{
  CollectionExport *data = reinterpret_cast<CollectionExport *>(ptr->data);
  const char *value_src = rna_CollectionExport_filepath_value_from_idprop(data);
  return value_src ? strlen(value_src) : 0;
}
static void rna_CollectionExport_filepath_set(PointerRNA *ptr, const char *value)
{
  CollectionExport *data = reinterpret_cast<CollectionExport *>(ptr->data);
  if (!data->export_properties) {
    IDPropertyTemplate val{};
    data->export_properties = IDP_New(IDP_GROUP, &val, "export_properties");
  }
  IDProperty *group = data->export_properties;
  /* By convention all exporters are expected to have a `filepath` property.
   * See #WM_operator_properties_filesel. */
  const char *prop_id = "filepath";
  const size_t value_maxsize = FILE_MAX;
  IDProperty *prop = IDP_GetPropertyFromGroup(group, prop_id);
  if (prop && prop->type != IDP_STRING) {
    IDP_FreeFromGroup(group, prop);
    prop = nullptr;
  }
  if (prop == nullptr) {
    prop = IDP_NewStringMaxSize(value, value_maxsize, prop_id);
    IDP_AddToGroup(group, prop);
  }
  else {
    IDP_AssignStringMaxSize(prop, value, value_maxsize);
  }
}

}  // namespace blender

#else

namespace blender {

/* collection.objects */
static void rna_def_collection_objects(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("CollectionObjects");
  rna::StructBuilder srna = rna::add_struct(brna, "CollectionObjects");
  srna.sdna("Collection")
      .label("Collection Objects")
      .description("Collection of collection objects");

  /* add object */
  rna::FunctionBuilder func = srna.add_function("link", "rna_Collection_objects_link");
  func.use_reports().use_main().description("Add this object to a collection");
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("Object to add")
      .never_null()
      .required();

  /* remove object */
  func = srna.add_function("unlink", "rna_Collection_objects_unlink");
  func.description("Remove this object from a collection").use_reports().use_main();
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("Object to remove")
      .required();
}

/* collection.children */
static void rna_def_collection_children(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("CollectionChildren");
  rna::StructBuilder srna = rna::add_struct(brna, "CollectionChildren");
  srna.sdna("Collection")
      .label("Collection Children")
      .description("Collection of child collections");

  /* add child */
  rna::FunctionBuilder func = srna.add_function("link", "rna_Collection_children_link");
  func.use_reports().use_main().description("Add this collection as child of this collection");
  func.add_pointer("child")
      .struct_type("Collection")
      .label("")
      .description("Collection to add")
      .never_null()
      .required();

  /* remove child */
  func = srna.add_function("unlink", "rna_Collection_children_unlink");
  func.description("Remove this child collection from a collection").use_reports().use_main();
  func.add_pointer("child")
      .struct_type("Collection")
      .label("")
      .description("Collection to remove")
      .required();
}

static void rna_def_collection_exporters(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("CollectionExports");
  rna::StructBuilder srna = rna::add_struct(brna, "CollectionExports");
  srna.sdna("Collection").label("Export Handlers").description("Collection of export handlers");

  rna::FunctionBuilder func = srna.add_function("new", "rna_CollectionExport_new");
  func.description("Add an export handler to the collection").use_reports();
  func.add_enum("type")
      .label("Type")
      .description("The type of export handler to add")
      .items(rna_enum_dummy_DEFAULT_items)
      .funcs(nullptr, nullptr, "rna_CollectionExport_type_itemf")
      .enum_no_context()
      .required();
  func.add_string("name").label("Name").description("Name of the new export handler");
  func.add_pointer("exporter")
      .struct_type("CollectionExport")
      .label("")
      .description("Newly created export handler")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_CollectionExport_remove");
  func.description("Remove an export handler from the collection");
  func.add_pointer("exporter")
      .struct_type("CollectionExport")
      .label("")
      .description("Export Handler to remove")
      .required();

  func = srna.add_function("move", "rna_CollectionExport_move");
  func.description("Move an export handler").use_reports();
  func.add_int("from_index")
      .label("From Index")
      .description("Index to move")
      .default_value(-1)
      .range(INT_MIN, INT_MAX)
      .soft_range(0, 10000)
      .required();
  func.add_int("to_index")
      .label("To Index")
      .description("Target index")
      .default_value(-1)
      .range(INT_MIN, INT_MAX)
      .soft_range(0, 10000)
      .required();
}

static void rna_def_collection_light_linking(BlenderRNA *brna)
{
  /* TODO(sergey): Use proper icons. */
  static const EnumPropertyItem light_linking_state_items[] = {
      {COLLECTION_LIGHT_LINKING_STATE_INCLUDE, "INCLUDE", ICON_OUTLINER_OB_LIGHT, "Include", ""},
      {COLLECTION_LIGHT_LINKING_STATE_EXCLUDE, "EXCLUDE", ICON_LIGHT, "Exclude", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  RNA_define_lib_overridable(true);

  rna::StructBuilder srna = rna::add_struct(brna, "CollectionLightLinking");
  srna.sdna("CollectionLightLinking")
      .label("Collection Light Linking")
      .description("Light linking settings of objects and children collections of a collection")
      .path_func("rna_CollectionLightLinking_path");

  /* Light state. */
  srna.add_enum("link_state")
      .items(light_linking_state_items)
      .label("Link State")
      .description("Light or shadow receiving state of the object or collection")
      .animatable(false)
      .update(NC_OBJECT | ND_DRAW, "rna_CollectionLightLinking_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_collection_object(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CollectionObject");
  srna.sdna("CollectionObject")
      .label("Collection Object")
      .description("Object of a collection with its collection related settings");

  RNA_define_lib_overridable(true);

  /* Sort Index. */
  srna.add_int("sort_index")
      .sdna("sort_index")
      .label("Sort Index")
      .description("Custom sort index of the object in the collection")
      .update(NC_SCENE | ND_LAYER, "rna_Collection_sort_index_update");

  /* Sort Index Child. */
  srna.add_int("parented_sort_index")
      .sdna("parented_sort_index")
      .label("Sort Index Child")
      .description("Custom sort index when the object is shown under a parent of another object")
      .update(NC_SCENE | ND_LAYER, "rna_Collection_sort_index_update");

  /* Light Linking. */
  srna.add_pointer("light_linking")
      .never_null()
      .struct_type("CollectionLightLinking")
      .label("Light Linking")
      .description("Light linking settings of the collection");

  RNA_define_lib_overridable(false);
}

static void rna_def_collection_child(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CollectionChild");
  srna.sdna("CollectionChild")
      .label("Collection Child")
      .description("Child collection with its collection related settings");

  RNA_define_lib_overridable(true);

  /* Sort Index. */
  srna.add_int("sort_index")
      .sdna("sort_index")
      .label("Sort Index")
      .description("Custom sort index of the collection in the parent collection")
      .update(NC_SCENE | ND_LAYER, "rna_Collection_sort_index_update");

  /* Light Linking. */
  srna.add_pointer("light_linking")
      .never_null()
      .struct_type("CollectionLightLinking")
      .label("Light Linking")
      .description("Light linking settings of the collection object");

  RNA_define_lib_overridable(false);
}

static void rna_def_collection_importer_data(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CollectionImport");
  srna.sdna("CollectionImport")
      .label("Collection Import Data")
      .description("Importer configured for the collection");

  srna.add_pointer("archive_library")
      .sdna("runtime->archive_library")
      .struct_type("Library")
      .funcs("rna_CollectionImport_archive_library_get")
      .label("Imported Library")
      .description(
          "Archive library owning all imported data from this collection "
          "importer (None if no data has been imported yet)")
      .editable(false);

  srna.add_bool("is_open")
      .sdna("flag", IO_HANDLER_PANEL_OPEN)
      .label("Is Open")
      .description("Whether the panel is expanded or closed")
      .no_deg_update()
      .update(NC_SPACE | ND_SPACE_PROPERTIES);

  srna.add_pointer("import_properties")
      .struct_type("PropertyGroup")
      .label("Import Properties")
      .description("Properties associated with the configured importer")
      .funcs("rna_CollectionImport_import_properties_get");

  /* Wrap the operator property for same reason as the CollectionExport filepath property below. */
  srna.add_string("filepath", PROP_FILEPATH)
      .path_supports_blend_relative()
      .funcs("rna_CollectionImport_filepath_get",
             "rna_CollectionImport_filepath_length",
             "rna_CollectionImport_filepath_set")
      .maxlength(FILE_MAX)
      .label("File Path")
      .description("The file path used for importing")
      .no_deg_update()
      .editable_func("rna_CollectionImport_filepath_is_editable")
      .update(NC_SPACE | ND_SPACE_PROPERTIES);
}

static void rna_def_collection_exporter_data(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CollectionExport");
  srna.sdna("CollectionExport")
      .label("Collection Export Data")
      .description("Exporter configured for the collection");

  srna.add_string("name").name_property().funcs(nullptr, nullptr, "rna_CollectionExport_name_set");
  srna.label("Name").description("");

  srna.add_bool("is_open")
      .sdna("flag", IO_HANDLER_PANEL_OPEN)
      .label("Is Open")
      .description("Whether the panel is expanded or closed")
      .no_deg_update()
      .update(NC_SPACE | ND_SPACE_PROPERTIES);

  srna.add_pointer("export_properties")
      .struct_type("PropertyGroup")
      .label("Export Properties")
      .description("Properties associated with the configured exporter")
      .funcs("rna_CollectionExport_export_properties_get");

  /* Wrap the operator property because exposing the operator property directly
   * causes problems, as the operator property typically wont support
   * #PROP_PATH_SUPPORTS_BLEND_RELATIVE, when the collection property does since
   * it's expanded before passing it to the operator, see #137856 & #137507. */
  srna.add_string("filepath", PROP_FILEPATH)
      .path_supports_blend_relative()
      .funcs("rna_CollectionExport_filepath_get",
             "rna_CollectionExport_filepath_length",
             "rna_CollectionExport_filepath_set")
      .maxlength(FILE_MAX)
      .label("File Path")
      .description("The file path used for exporting")
      .no_deg_update()
      .update(NC_SPACE | ND_SPACE_PROPERTIES);
}

void RNA_def_collections(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "Collection", "ID");
  srna.label("Collection")
      .description("Collection of Object data-blocks")
      .icon(ICON_GROUP)
      /* This is done on save/load in `readfile.cc`,
       * removed if no objects are in the collection and not in a scene. */
      .id_refcount(false);

  RNA_define_lib_overridable(true);

  srna.add_float_array("instance_offset", 3, PROP_TRANSLATION)
      .label("Instance Offset")
      .description("Offset from the origin to use when instancing")
      .soft_range(-10000.0, 10000.0)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_OBJECT | ND_DRAW, "rna_Collection_instance_offset_update");

  prop = srna.add_collection("objects")
             .struct_type("Object")
             .override_funcs(nullptr, nullptr, "rna_Collection_objects_override_apply")
             .label("Objects")
             .description("Objects that are directly in this collection")
             .funcs("rna_Collection_objects_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_Collection_objects_get");
  rna_def_collection_objects(brna, prop);

  srna.add_collection("all_objects")
      .struct_type("Object")
      .label("All Objects")
      .description("Objects that are in this collection and its child collections")
      .override_no_comparison()
      .overridable_library(false)
      .funcs("rna_Collection_all_objects_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_Collection_all_objects_get");

  prop = srna.add_collection("children")
             .struct_type("Collection")
             .override_funcs(nullptr, nullptr, "rna_Collection_children_override_apply")
             .label("Children")
             .description("Collections that are immediate children of this collection")
             .funcs("rna_Collection_children_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_Collection_children_get");
  rna_def_collection_children(brna, prop);

  /* Collection objects. */
  srna.add_collection("collection_objects")
      .struct_type("CollectionObject")
      .sdna("gobject")
      .label("Collection Objects")
      .description("Objects of the collection with their parent-collection-specific settings");
  /* TODO(sergey): Functions to link and unlink objects. */

  /* Children collections. */
  srna.add_collection("collection_children")
      .struct_type("CollectionChild")
      .sdna("children")
      .label("Collection Children")
      .description("Children collections with their parent-collection-specific settings");

  /* Importer Handler. */
  srna.add_pointer("importer")
      .struct_type("CollectionImport")
      .label("Collection Import Handler")
      .description("Import Handler configured for the collection");

  /* Export Handlers. */
  prop = srna.add_collection("exporters")
             .struct_type("CollectionExport")
             .sdna("exporters")
             .label("Collection Export Handlers")
             .description("Export Handlers configured for the collection");
  rna_def_collection_exporters(brna, prop);

  srna.add_int("active_exporter_index", PROP_UNSIGNED)
      .animatable(false)
      .label("Active Collection Exporter Index")
      .description("Active index in the exporters list");

  /* TODO(sergey): Functions to link and unlink collections. */

  /* Flags */
  srna.add_bool("hide_select")
      .sdna("flag", COLLECTION_HIDE_SELECT)
      .funcs(nullptr, "rna_Collection_hide_select_set")
      .animatable(false)
      .icon(ICON_RESTRICT_SELECT_OFF, -1)
      .label("Disable Selection")
      .description("Disable selection in viewport")
      .update(NC_SCENE | ND_LAYER_CONTENT, "rna_Collection_flag_update");

  srna.add_bool("hide_viewport")
      .sdna("flag", COLLECTION_HIDE_VIEWPORT)
      .funcs(nullptr, "rna_Collection_hide_viewport_set")
      .animatable(false)
      .icon(ICON_RESTRICT_VIEW_OFF, -1)
      .label("Disable in Viewports")
      .description("Globally disable in viewports")
      .update(NC_SCENE | ND_LAYER_CONTENT, "rna_Collection_flag_update");

  srna.add_bool("hide_render")
      .sdna("flag", COLLECTION_HIDE_RENDER)
      .funcs(nullptr, "rna_Collection_hide_render_set")
      .animatable(false)
      .icon(ICON_RESTRICT_RENDER_OFF, -1)
      .label("Disable in Renders")
      .description("Globally disable in renders")
      .update(NC_SCENE | ND_LAYER_CONTENT, "rna_Collection_flag_update");

  static const EnumPropertyItem rna_collection_lineart_usage[] = {
      {COLLECTION_LRT_INCLUDE,
       "INCLUDE",
       0,
       "Include",
       "Generate feature lines for this collection"},
      {COLLECTION_LRT_OCCLUSION_ONLY,
       "OCCLUSION_ONLY",
       0,
       "Occlusion Only",
       "Only use the collection to produce occlusion"},
      {COLLECTION_LRT_EXCLUDE, "EXCLUDE", 0, "Exclude", "Don't use this collection in Line Art"},
      {COLLECTION_LRT_INTERSECTION_ONLY,
       "INTERSECTION_ONLY",
       0,
       "Intersection Only",
       "Only generate intersection lines for this collection"},
      {COLLECTION_LRT_NO_INTERSECTION,
       "NO_INTERSECTION",
       0,
       "No Intersection",
       "Include this collection but do not generate intersection lines"},
      {COLLECTION_LRT_FORCE_INTERSECTION,
       "FORCE_INTERSECTION",
       0,
       "Force Intersection",
       "Generate intersection lines even with objects that disabled intersection"},
      {0, nullptr, 0, nullptr, nullptr}};

  srna.add_enum("lineart_usage")
      .items(rna_collection_lineart_usage)
      .label("Usage")
      .description("How to use this collection in Line Art calculation")
      .update(NC_SCENE);

  srna.add_bool("lineart_use_intersection_mask")
      .sdna("lineart_flags", 1)
      .label("Use Intersection Masks")
      .description("Use custom intersection mask for faces in this collection")
      .update(NC_SCENE);

  srna.add_bool_array("lineart_intersection_mask", 8)
      .sdna_bitset("lineart_intersection_mask", 1 << 0)
      .label("Masks")
      .description("Intersection generated by this collection will have this mask value")
      .update(NC_SCENE);

  srna.add_int("lineart_intersection_priority")
      .label("Intersection Priority")
      .description(
          "The intersection line will be included into the object with the "
          "higher intersection priority value")
      .update(NC_SCENE);

  srna.add_bool("use_lineart_intersection_priority")
      .default_value(false)
      .sdna("lineart_flags", COLLECTION_LRT_USE_INTERSECTION_PRIORITY)
      .label("Use Intersection Priority")
      .description("Assign intersection priority value for this collection")
      .update(NC_SCENE);

  srna.add_enum("color_tag")
      .sdna("color_tag")
      .funcs("rna_Collection_color_tag_get", "rna_Collection_color_tag_set")
      .items(rna_enum_collection_color_items)
      .label("Collection Color")
      .description("Color tag for a collection")
      .update(NC_SCENE | ND_LAYER_CONTENT, "rna_Collection_color_tag_update");

  RNA_define_lib_overridable(false);

  rna_def_collection_light_linking(brna);
  rna_def_collection_object(brna);
  rna_def_collection_child(brna);
  rna_def_collection_importer_data(brna);
  rna_def_collection_exporter_data(brna);
}

}  // namespace blender

#endif
