/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "BLI_path_utils.hh"
#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "DNA_asset_types.h"
#include "DNA_defs.h"

#include "rna_internal.hh"

namespace blender {

const EnumPropertyItem rna_enum_asset_library_type_items[] = {
    {ASSET_LIBRARY_ALL,
     "ALL",
     0,
     "All Libraries",
     "Show assets from all of the listed asset libraries"},
    {ASSET_LIBRARY_LOCAL,
     "LOCAL",
     0,
     "Current File",
     "Show the assets currently available in this Blender session"},
    {ASSET_LIBRARY_ESSENTIALS,
     "ESSENTIALS",
     0,
     "Essentials",
     "Show basic building blocks and utilities coming with Blender"},
    {ASSET_LIBRARY_ONLINE_ESSENTIALS,
     "ONLINE_ESSENTIALS",
     0,
     "Online Essentials",
     "Show additional building blocks and utilities available online"},
    {ASSET_LIBRARY_CUSTOM,
     "CUSTOM",
     0,
     "Custom",
     "Show assets from the asset libraries configured in the Preferences"},
    {0, nullptr, 0, nullptr, nullptr},
};

/* Note that these identifiers are written to the asset index, see #asset_indexer.cc. */
const EnumPropertyItem rna_enum_asset_import_method_items[] = {
    {ASSET_IMPORT_LINK, "LINK", ICON_LINK_BLEND, "Link", "Import the assets as linked data-block"},
    {ASSET_IMPORT_APPEND,
     "APPEND",
     ICON_APPEND_BLEND,
     "Append",
     "Import the assets as copied data-block, with no link to the original asset data-block"},
    {ASSET_IMPORT_APPEND_REUSE,
     "APPEND_REUSE",
     ICON_APPEND_BLEND,
     "Append (Reuse Data)",
     "Import the assets as copied data-block while avoiding multiple copies of nested, "
     "typically heavy data. For example the textures of a material asset, or the mesh of an "
     "object asset, don't have to be copied every time this asset is imported. The instances of "
     "the asset share the data instead."},
    {ASSET_IMPORT_PACK,
     "PACK",
     ICON_PACKAGE,
     "Pack",
     "Import the asset as linked data-block, and pack it in the current file (ensures that it "
     "remains unchanged in case the library data is modified, is not available anymore, etc.)"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <algorithm>
#  include <fmt/format.h>

#  include "AS_asset_library.hh"
#  include "AS_asset_representation.hh"
#  include "AS_essentials_library.hh"

#  include "BKE_asset.hh"
#  include "BKE_context.hh"
#  include "BKE_preferences.h"
#  include "BKE_report.hh"

#  include "BLI_listbase.hh"
#  include "BLI_string.hh"
#  include "BLI_uuid.hh"

#  include "ED_asset.hh"
#  include "ED_fileselect.hh"

#  include "RNA_access.hh"

namespace blender {

using namespace asset_system;

static std::optional<std::string> rna_AssetMetaData_path(const PointerRNA * /*ptr*/)
{
  return "asset_data";
}

static bool rna_AssetMetaData_editable_from_owner_id(const ID *owner_id,
                                                     const AssetMetaData *asset_data,
                                                     const char **r_info)
{
  if (owner_id && asset_data && (owner_id->asset_data == asset_data)) {
    return true;
  }

  if (r_info) {
    *r_info = N_(
        "Asset metadata from external libraries cannot be edited. Only assets stored in the "
        "current file can be edited.");
  }
  return false;
}

int rna_AssetMetaData_editable(const PointerRNA *ptr, const char **r_info)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);

  return rna_AssetMetaData_editable_from_owner_id(ptr->owner_id, asset_data, r_info) ?
             PROP_EDITABLE :
             PropertyFlag(0);
}

static std::optional<std::string> rna_AssetTag_path(const PointerRNA *ptr)
{
  const AssetTag *asset_tag = static_cast<const AssetTag *>(ptr->data);
  char asset_tag_name_esc[sizeof(asset_tag->name) * 2];
  BLI_str_escape(asset_tag_name_esc, asset_tag->name);
  return fmt::format("asset_data.tags[\"{}\"]", asset_tag_name_esc);
}

static int rna_AssetTag_editable(const PointerRNA *ptr, const char **r_info)
{
  AssetTag *asset_tag = static_cast<AssetTag *>(ptr->data);
  ID *owner_id = ptr->owner_id;
  if (owner_id && owner_id->asset_data) {
    BLI_assert_msg(BLI_findindex(&owner_id->asset_data->tags, asset_tag) != -1,
                   "The owner of the asset tag pointer is not the asset ID containing the tag");
    UNUSED_VARS_NDEBUG(asset_tag);
  }

  return rna_AssetMetaData_editable_from_owner_id(
             ptr->owner_id, owner_id ? owner_id->asset_data : nullptr, r_info) ?
             PROP_EDITABLE :
             PropertyFlag(0);
}

static AssetTag *rna_AssetMetaData_tag_new(
    ID *id, AssetMetaData *asset_data, ReportList *reports, const char *name, bool skip_if_exists)
{
  const char *disabled_info = nullptr;
  if (!rna_AssetMetaData_editable_from_owner_id(id, asset_data, &disabled_info)) {
    BKE_report(reports, RPT_WARNING, disabled_info);
    return nullptr;
  }

  AssetTag *tag = nullptr;

  if (skip_if_exists) {
    AssetTagEnsureResult result = BKE_asset_metadata_tag_ensure(asset_data, name);

    if (!result.is_new) {
      BKE_reportf(
          reports, RPT_WARNING, "Tag '%s' already present for given asset", result.tag->name);
      /* Report, but still return valid item. */
    }
    tag = result.tag;
  }
  else {
    tag = BKE_asset_metadata_tag_add(asset_data, name);
  }

  return tag;
}

static void rna_AssetMetaData_tag_remove(ID *id,
                                         AssetMetaData *asset_data,
                                         ReportList *reports,
                                         PointerRNA *tag_ptr)
{
  const char *disabled_info = nullptr;
  if (!rna_AssetMetaData_editable_from_owner_id(id, asset_data, &disabled_info)) {
    BKE_report(reports, RPT_WARNING, disabled_info);
    return;
  }

  AssetTag *tag = static_cast<AssetTag *>(tag_ptr->data);
  if (BLI_findindex(&asset_data->tags, tag) == -1) {
    BKE_reportf(reports, RPT_ERROR, "Tag '%s' not found in given asset", tag->name);
    return;
  }

  BKE_asset_metadata_tag_remove(asset_data, tag);
  tag_ptr->invalidate();
}

static IDProperty **rna_AssetMetaData_idprops(PointerRNA *ptr)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);
  return &asset_data->properties;
}

static void rna_AssetMetaData_author_get(PointerRNA *ptr, char *value)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);

  if (asset_data->author) {
    strcpy(value, asset_data->author);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_AssetMetaData_author_length(PointerRNA *ptr)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);
  return asset_data->author ? strlen(asset_data->author) : 0;
}

static void rna_AssetMetaData_author_set(PointerRNA *ptr, const char *value)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);

  if (asset_data->author) {
    MEM_delete(asset_data->author);
  }

  if (value[0]) {
    asset_data->author = BLI_strdup(value);
  }
  else {
    asset_data->author = nullptr;
  }
}

static void rna_AssetMetaData_description_get(PointerRNA *ptr, char *value)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);

  if (asset_data->description) {
    strcpy(value, asset_data->description);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_AssetMetaData_description_length(PointerRNA *ptr)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);
  return asset_data->description ? strlen(asset_data->description) : 0;
}

static void rna_AssetMetaData_description_set(PointerRNA *ptr, const char *value)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);

  if (asset_data->description) {
    MEM_delete(asset_data->description);
  }

  if (value[0]) {
    asset_data->description = BLI_strdup(value);
  }
  else {
    asset_data->description = nullptr;
  }
}

static void rna_AssetMetaData_copyright_get(PointerRNA *ptr, char *value)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);

  if (asset_data->copyright) {
    strcpy(value, asset_data->copyright);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_AssetMetaData_copyright_length(PointerRNA *ptr)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);
  return asset_data->copyright ? strlen(asset_data->copyright) : 0;
}

static void rna_AssetMetaData_copyright_set(PointerRNA *ptr, const char *value)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);

  if (asset_data->copyright) {
    MEM_delete(asset_data->copyright);
  }

  if (value[0]) {
    asset_data->copyright = BLI_strdup(value);
  }
  else {
    asset_data->copyright = nullptr;
  }
}

static void rna_AssetMetaData_license_get(PointerRNA *ptr, char *value)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);

  if (asset_data->license) {
    strcpy(value, asset_data->license);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_AssetMetaData_license_length(PointerRNA *ptr)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);
  return asset_data->license ? strlen(asset_data->license) : 0;
}

static void rna_AssetMetaData_license_set(PointerRNA *ptr, const char *value)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);

  if (asset_data->license) {
    MEM_delete(asset_data->license);
  }

  if (value[0]) {
    asset_data->license = BLI_strdup(value);
  }
  else {
    asset_data->license = nullptr;
  }
}

static void rna_AssetMetaData_active_tag_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  const AssetMetaData *asset_data = static_cast<const AssetMetaData *>(ptr->data);
  *min = *softmin = 0;
  *max = *softmax = std::max(int(asset_data->tot_tags - 1), 0);
}

static void rna_AssetMetaData_catalog_id_get(PointerRNA *ptr, char *value)
{
  const AssetMetaData *asset_data = static_cast<const AssetMetaData *>(ptr->data);
  BLI_uuid_format(value, asset_data->catalog_id);
}

static int rna_AssetMetaData_catalog_id_length(PointerRNA * /*ptr*/)
{
  return UUID_STRING_SIZE - 1;
}

static void rna_AssetMetaData_catalog_id_set(PointerRNA *ptr, const char *value)
{
  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);
  bUUID new_uuid;

  if (value[0] == '\0') {
    BKE_asset_metadata_catalog_id_clear(asset_data);
    return;
  }

  if (!BLI_uuid_parse_string(&new_uuid, value)) {
    /* TODO(@sybren): raise ValueError exception once that's possible from an RNA setter. */
    printf("UUID %s not formatted correctly, ignoring new value\n", value);
    return;
  }

  /* This just sets the new UUID and clears the catalog simple name. The actual
   * catalog simple name will be updated by some update function, as it
   * needs the asset library from the context. */
  /* TODO(Sybren): write that update function. */
  BKE_asset_metadata_catalog_id_set(asset_data, new_uuid, "");
}

void rna_AssetMetaData_catalog_id_update(bContext *C, PointerRNA *ptr)
{
  SpaceFile *sfile = CTX_wm_space_file(C);
  if (sfile == nullptr) {
    /* Until there is a proper Asset Service available, it's only possible to get the asset library
     * from within the asset browser context. */
    return;
  }

  asset_system::AssetLibrary *asset_library = ED_fileselect_active_asset_library_get(sfile);
  if (asset_library == nullptr) {
    /* The SpaceFile may not be an asset browser but a regular file browser. */
    return;
  }

  AssetMetaData *asset_data = static_cast<AssetMetaData *>(ptr->data);
  asset_library->refresh_catalog_simplename(asset_data);
}

static const EnumPropertyItem *rna_AssetMetaData_preferred_import_method_itemf(
    bContext * /*C*/, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/, bool *r_free)
{
  EnumPropertyItem *items = nullptr;
  int items_num = 0;
  for (const EnumPropertyItem *item = rna_enum_asset_import_method_items; item->identifier; item++)
  {
    switch (eAssetImportMethod(item->value)) {
      case ASSET_IMPORT_APPEND_REUSE: {
        if (U.experimental.no_data_block_packing) {
          RNA_enum_item_add(&items, &items_num, item);
        }
        break;
      }
      case ASSET_IMPORT_PACK: {
        if (!U.experimental.no_data_block_packing) {
          RNA_enum_item_add(&items, &items_num, item);
        }
        break;
      }
      default: {
        RNA_enum_item_add(&items, &items_num, item);
        break;
      }
    }
  }
  RNA_enum_item_end(&items, &items_num);
  *r_free = true;
  return items;
}

int rna_AssetMetaData_preferred_import_method_default(PointerRNA * /*ptr*/, PropertyRNA * /*prop*/)
{
  return U.experimental.no_data_block_packing ? ASSET_IMPORT_APPEND_REUSE : ASSET_IMPORT_PACK;
}

static int rna_AssetLibrary_type_get(PointerRNA *ptr)
{
  asset_system::AssetLibrary *asset_library = static_cast<asset_system::AssetLibrary *>(ptr->data);
  return asset_library->library_type();
}

static bool rna_AssetLibrary_is_editable_get(PointerRNA *ptr)
{
  asset_system::AssetLibrary *asset_library = static_cast<asset_system::AssetLibrary *>(ptr->data);
  return !asset_library->is_read_only();
}

static PointerRNA rna_AssetLibrary_user_library_get(PointerRNA *ptr)
{
  const asset_system::AssetLibrary *asset_library = static_cast<asset_system::AssetLibrary *>(
      ptr->data);
  const std::optional<AssetLibraryReference> library_ref = asset_library->library_reference();
  if (!library_ref || (library_ref->type != ASSET_LIBRARY_CUSTOM)) {
    return {};
  }
  bUserAssetLibrary *user_library = BKE_preferences_asset_library_find_index(
      &U, library_ref->custom_library_index);
  return RNA_pointer_create_discrete(nullptr, RNA_UserAssetLibrary, user_library);
}

static const char *rna_AssetLibrary_online_assets_url()
{
  return asset_system::online_essentials_url().c_str();
}

static const char *rna_AssetLibrary_online_assets_cache_path()
{
  return asset_system::online_essentials_cache_directory_path().c_str();
}

static void rna_AssetRepresentation_name_get(PointerRNA *ptr, char *value)
{
  const AssetRepresentation *asset = static_cast<const AssetRepresentation *>(ptr->data);
  const StringRefNull name = asset->get_name();
  BLI_strncpy(value, name.c_str(), name.size() + 1);
}

static int rna_AssetRepresentation_name_length(PointerRNA *ptr)
{
  const AssetRepresentation *asset = static_cast<const AssetRepresentation *>(ptr->data);
  const StringRefNull name = asset->get_name();
  return name.size();
}

static PointerRNA rna_AssetRepresentation_owner_asset_library_get(PointerRNA *ptr)
{
  AssetRepresentation *asset = static_cast<AssetRepresentation *>(ptr->data);
  return RNA_pointer_create_discrete(nullptr, RNA_AssetLibrary, &asset->owner_asset_library());
}

static PointerRNA rna_AssetRepresentation_metadata_get(PointerRNA *ptr)
{
  const AssetRepresentation *asset = static_cast<const AssetRepresentation *>(ptr->data);

  AssetMetaData &asset_data = asset->get_metadata();

  /* Note that for local ID assets, the asset metadata is owned by the ID. Let the pointer inherit
   * accordingly, so that the #PointerRNA.owner_id is set to the ID, and the metadata can be
   * recognized as editable. */

  if (asset->is_local_id()) {
    PointerRNA id_ptr = RNA_id_pointer_create(asset->local_id());
    return RNA_pointer_create_with_parent(id_ptr, RNA_AssetMetaData, &asset_data);
  }

  return RNA_pointer_create_with_parent(*ptr, RNA_AssetMetaData, &asset_data);
}

static int rna_AssetRepresentation_id_type_get(PointerRNA *ptr)
{
  const AssetRepresentation *asset = static_cast<const AssetRepresentation *>(ptr->data);
  return asset->get_id_type();
}

static PointerRNA rna_AssetRepresentation_local_id_get(PointerRNA *ptr)
{
  const AssetRepresentation *asset = static_cast<const AssetRepresentation *>(ptr->data);
  return RNA_id_pointer_create(asset->local_id());
}

static void rna_AssetRepresentation_full_library_path_get(PointerRNA *ptr, char *value)
{
  const AssetRepresentation *asset = static_cast<const AssetRepresentation *>(ptr->data);
  const std::string full_library_path = asset->full_library_path();
  BLI_strncpy(value, full_library_path.c_str(), full_library_path.size() + 1);
}

static int rna_AssetRepresentation_full_library_path_length(PointerRNA *ptr)
{
  const AssetRepresentation *asset = static_cast<const AssetRepresentation *>(ptr->data);
  const std::string full_library_path = asset->full_library_path();
  return full_library_path.size();
}

static void rna_AssetRepresentation_full_path_get(PointerRNA *ptr, char *value)
{
  const AssetRepresentation *asset = static_cast<const AssetRepresentation *>(ptr->data);
  const std::string full_path = asset->full_path();
  BLI_strncpy(value, full_path.c_str(), full_path.size() + 1);
}

static int rna_AssetRepresentation_full_path_length(PointerRNA *ptr)
{
  const AssetRepresentation *asset = static_cast<const AssetRepresentation *>(ptr->data);
  const std::string full_path = asset->full_path();
  return full_path.size();
}

static bool rna_AssetRepresentation_is_online_get(PointerRNA *ptr)
{
  const AssetRepresentation *asset = static_cast<const AssetRepresentation *>(ptr->data);
  return asset->is_online_only();
}

const EnumPropertyItem *rna_asset_library_ui_reference_itemf(bContext * /*C*/,
                                                             PointerRNA * /*ptr*/,
                                                             PropertyRNA * /*prop*/,
                                                             bool *r_free)
{
  const EnumPropertyItem *items = ed::asset::library_reference_to_rna_enum_itemf(
      /* Include all valid libraries for the user to choose from. */
      /*include_readonly=*/true,
      /*include_current_file=*/true,
      /*include_remote_libraries=*/true,
      /*include_separate_online_essentials=*/false);
  if (!items) {
    *r_free = false;
    return rna_enum_dummy_NULL_items;
  }
  *r_free = true;
  return items;
}

}  // namespace blender

#else

namespace blender {

static void rna_def_asset_tag(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "AssetTag");
  srna.path_func("rna_AssetTag_path")
      .label("Asset Tag")
      .description("User defined tag (name token)");

  srna.add_string("name")
      .editable_func("rna_AssetTag_editable")
      .maxlength(MAX_NAME)
      .label("Name")
      .description("The identifier that makes up this tag")
      .name_property();
}

static void rna_def_asset_tags_api(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("AssetTags");
  rna::StructBuilder srna = rna::add_struct(brna, "AssetTags");
  srna.sdna("AssetMetaData").label("Asset Tags").description("Collection of custom asset tags");

  /* Tag collection */
  rna::FunctionBuilder func = srna.add_function("new", "rna_AssetMetaData_tag_new");
  func.description("Add a new tag to this asset").use_self_id().use_reports();
  func.add_string("name").label("Name").maxlength(MAX_NAME).required();
  func.add_bool("skip_if_exists")
      .label("Skip if Exists")
      .description("Do not add a new tag if one of the same type already exists");
  /* return type */
  func.add_pointer("tag")
      .struct_type("AssetTag")
      .label("")
      .description("New tag")
      .function_return();

  func = srna.add_function("remove", "rna_AssetMetaData_tag_remove");
  func.description("Remove an existing tag from this asset").use_self_id().use_reports();
  /* tag to remove */
  func.add_pointer("tag")
      .struct_type("AssetTag")
      .label("")
      .description("Removed tag")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_asset_data(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "AssetMetaData");
  srna.path_func("rna_AssetMetaData_path")
      .label("Asset Data")
      .description("Additional data stored for an asset data-block")
      //  .icon(ICON_ASSET) /* TODO: Icon doesn't exist! */
      /* The struct has custom properties, but no pointer properties to other IDs! */
      /* FIXME: These need to remain 'user-defined' properties for now, as they are _not_
       * accessible through RNA system. Current situation is not great, as these idprops are
       * technically system-defined (users have no access/control over them), yet they behave as
       * user-defined ones. Ultimately it's a similar issue as with the 'Node Modifier' - though
       * not sure the same solution (actually using RNA access to them) would be desired here?. */
      .idprops_func("rna_AssetMetaData_idprops")
      .no_datablock_idproperties(); /* Mandatory! */

  srna.add_string("author")
      .editable_func("rna_AssetMetaData_editable")
      .funcs("rna_AssetMetaData_author_get",
             "rna_AssetMetaData_author_length",
             "rna_AssetMetaData_author_set")
      .label("Author")
      .description("Name of the creator of the asset");

  srna.add_string("description")
      .editable_func("rna_AssetMetaData_editable")
      .funcs("rna_AssetMetaData_description_get",
             "rna_AssetMetaData_description_length",
             "rna_AssetMetaData_description_set")
      .label("Description")
      .description("A description of the asset to be displayed for the user");

  srna.add_string("copyright")
      .editable_func("rna_AssetMetaData_editable")
      .funcs("rna_AssetMetaData_copyright_get",
             "rna_AssetMetaData_copyright_length",
             "rna_AssetMetaData_copyright_set")
      .label("Copyright")
      .description(
          "Copyright notice for this asset. An empty copyright notice does not necessarily "
          "indicate "
          "that this is copyright-free. Contact the author if any clarification is needed.");

  srna.add_string("license")
      .editable_func("rna_AssetMetaData_editable")
      .funcs("rna_AssetMetaData_license_get",
             "rna_AssetMetaData_license_length",
             "rna_AssetMetaData_license_set")
      .label("License")
      .description(
          "The type of license this asset is distributed under. An empty license "
          "name does not necessarily indicate that this is free of licensing "
          "terms. Contact the author if any clarification is needed.");

  prop = srna.add_collection("tags")
             .struct_type("AssetTag")
             .editable_func("rna_AssetMetaData_editable")
             .label("Tags")
             .description(
                 "Custom tags (name tokens) for the asset, used for filtering and "
                 "general asset management");
  rna_def_asset_tags_api(brna, prop);

  srna.add_int("active_tag")
      .funcs(nullptr, nullptr, "rna_AssetMetaData_active_tag_range")
      .label("Active Tag")
      .description("Index of the tag set for editing");

  srna.add_string("catalog_id")
      .funcs("rna_AssetMetaData_catalog_id_get",
             "rna_AssetMetaData_catalog_id_length",
             "rna_AssetMetaData_catalog_id_set")
      .context_update()
      .update("rna_AssetMetaData_catalog_id_update")
      .label("Catalog UUID")
      .description(
          "Identifier for the asset's catalog, used by Blender to look up the "
          "asset's catalog path. Must be a UUID according to RFC4122.");

  srna.add_string("catalog_simple_name")
      .editable(false)
      .label("Catalog Simple Name")
      .description(
          "Simple name of the asset's catalog, for debugging and "
          "data recovery purposes");

  srna.add_bool("use_preferred_import_method")
      .sdna("flag", ASSETDATA_USE_OWN_IMPORT_METHOD)
      .editable_func("rna_AssetMetaData_editable")
      .label("Use Preferred Import Method")
      .description(
          "When \"Follow Asset or Preferences\" is selected for the import "
          "method in the Asset Browser, use the preferred import method of this asset");

  prop = srna.add_enum("preferred_import_method")
             .items(rna_enum_asset_import_method_items)
             .funcs(nullptr, nullptr, "rna_AssetMetaData_preferred_import_method_itemf")
             .default_func("rna_AssetMetaData_preferred_import_method_default")
             .editable_func("rna_AssetMetaData_editable");
  rna::PropertyBuilder(prop).label("Default Import Method").description(/* TODO */ "");
}

static void rna_def_asset_representation(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "AssetRepresentation");
  srna.label("Asset Representation")
      .description(
          "Information about an entity that makes it possible for the asset system "
          "to deal with the entity as asset");

  srna.add_string("name", PROP_FILENAME)
      .editable(false)
      .funcs("rna_AssetRepresentation_name_get", "rna_AssetRepresentation_name_length")
      .label("Name")
      .name_property();

  srna.add_pointer("owner_asset_library")
      .struct_type("AssetLibrary")
      .funcs("rna_AssetRepresentation_owner_asset_library_get")
      .label("Owner Asset Library")
      .description("The asset library containing this asset");

  srna.add_pointer("metadata")
      .struct_type("AssetMetaData")
      .funcs("rna_AssetRepresentation_metadata_get")
      .label("Asset Metadata")
      .description("Additional information about the asset");

  srna.add_enum("id_type")
      .items(rna_enum_id_type_items)
      .funcs("rna_AssetRepresentation_id_type_get")
      .editable(false)
      .label("Data-block Type")
      /* Won't ever actually return 'NONE' currently, this is just for information for once non-ID
       * assets are supported. */
      .description("The type of the data-block, if the asset represents one ('NONE' otherwise)")
      .translation_context(BLT_I18NCONTEXT_ID_ID);

  srna.add_pointer("local_id")
      .struct_type("ID")
      .funcs("rna_AssetRepresentation_local_id_get")
      .label("")
      .description(
          "The local data-block this asset represents; only valid if that is a "
          "data-block in this file");

  srna.add_string("full_library_path", PROP_FILENAME)
      .editable(false)
      .funcs("rna_AssetRepresentation_full_library_path_get",
             "rna_AssetRepresentation_full_library_path_length")
      .label("Full Library Path")
      .description("Absolute path to the .blend file containing this asset");

  srna.add_string("full_path", PROP_FILENAME)
      .editable(false)
      .funcs("rna_AssetRepresentation_full_path_get", "rna_AssetRepresentation_full_path_length")
      .label("Full Path")
      .description(
          "Absolute path to the .blend file containing this asset extended with the path "
          "of the asset inside the file");

  srna.add_bool("is_online")
      .editable(false)
      .funcs("rna_AssetRepresentation_is_online_get")
      .label("Is Online")
      .description("True if this asset is accessed via internet, not stored on disk");
}

static void rna_def_asset_library_reference(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "AssetLibraryReference");
  srna.label("Asset Library Reference").description("Identifier to refer to the asset library");
}

static void rna_def_asset_library(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "AssetLibrary");
  srna.label("Asset Library").description("Container for asset catalogs and assets");

  srna.add_enum("type")
      .items(rna_enum_asset_library_type_items)
      .funcs("rna_AssetLibrary_type_get")
      .editable(false)
      .label("Library Type");

  srna.add_bool("is_editable")
      .funcs("rna_AssetLibrary_is_editable_get")
      .editable(false)
      .label("Is Editable")
      .description(
          "Assets and catalogs in this library can be edited from the current Blender instance");

  srna.add_pointer("user_library")
      .struct_type("UserAssetLibrary")
      .editable(false)
      .funcs("rna_AssetLibrary_user_library_get")
      .label("User Library")
      .description("The preferences entry defining this library, if there is one");

  rna::FunctionBuilder func = srna.add_function("online_assets_url",
                                                "rna_AssetLibrary_online_assets_url");
  func.no_self();
  func.add_string("url")
      .label("URL")
      .description("Remote location of the Online Essentials library")
      .function_return();

  func = srna.add_function("online_assets_cache_path",
                           "rna_AssetLibrary_online_assets_cache_path");
  func.no_self();
  func.add_string("path")
      .label("Path")
      .description("Local location of the Online Essentials library's disk cache")
      .function_return();
}

rna::EnumPropertyBuilder rna_def_asset_library_ui_reference_common(rna::StructBuilder srna,
                                                                   const char *get,
                                                                   const char *set)
{
  return srna.add_enum("asset_library_reference")
      .items(rna_enum_asset_library_type_items)
      .funcs(get, set, "rna_asset_library_ui_reference_itemf");
}

static void rna_def_asset_weak_reference(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "AssetWeakReference");
  srna.label("Asset Weak Reference").description("Weak reference to some asset");

  srna.add_enum("asset_library_type").items(rna_enum_asset_library_type_items).editable(false);

  srna.add_string("asset_library_identifier").editable(false);

  srna.add_string("relative_asset_identifier").editable(false);
}

void RNA_def_asset(BlenderRNA *brna)
{
  RNA_define_animate_sdna(false);

  rna_def_asset_tag(brna);
  rna_def_asset_data(brna);
  rna_def_asset_library_reference(brna);
  rna_def_asset_library(brna);
  rna_def_asset_representation(brna);
  rna_def_asset_weak_reference(brna);

  RNA_define_animate_sdna(true);
}

}  // namespace blender

#endif
