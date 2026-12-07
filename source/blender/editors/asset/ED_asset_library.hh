/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edasset
 */

#pragma once

#include "BLI_function_ref.hh"
#include "BLI_string_ref.hh"
#include "DNA_asset_types.h"

#include "RNA_types.hh"

namespace blender {

struct bUserAssetLibrary;
struct bContext;
struct AssetLibraryReference;
struct StringPropertySearchVisitParams;

namespace asset_system {
class AssetCatalog;
class AssetCatalogPath;
class AssetRepresentation;
}  // namespace asset_system

namespace ed::asset {

/**
 * Return an index that can be used to uniquely identify \a library, assuming
 * that all relevant indices were created with this function.
 */
int library_reference_to_enum_value(const AssetLibraryReference *library);
/**
 * Return an asset library reference matching the index returned by
 * #library_reference_to_enum_value().
 */
AssetLibraryReference library_reference_from_enum_value(int value);
/**
 * Translate all available asset libraries to an RNA enum, whereby the enum values match the result
 * of #library_reference_to_enum_value() for any given library.
 *
 * Since this is meant for UI display, skips non-displayable libraries, that is, libraries with an
 * empty name or path.
 *
 * \param include_readonly: If set, the "All" and "Essentials" asset libraries will be added, which
 * cannot be written to.
 * \param include_current_file: If set, "Current File" asset library will be added.
 * \param include_remote_libraries: If set, all online asset libraries with a URL set will be
 * added.
 * \param include_separate_online_essentials: If set, the online essentials will be added as a
 *    separate library from the normal Essentials. Usually they are a part of the normal Essentials
 *    library.
 */
Span<EnumPropertyItem> library_reference_to_rna_enum_itemf(bool include_readonly,
                                                           bool include_current_file,
                                                           bool include_remote_libraries,
                                                           bool include_separate_online_essentials,
                                                           Vector<EnumPropertyItem> &r_items);
/**
 * Same as #library_reference_to_rna_enum_itemf(), but only includes custom on-disk asset libraries
 * (libraries on disk, configured in the Preferences). Online asset libraries will be excluded,
 * their on-disk location is just a cache.
 */
Span<EnumPropertyItem> custom_libraries_rna_enum_itemf(Vector<EnumPropertyItem> &r_items);

/**
 * Find the catalog with the given path in the library. Creates it in case it doesn't exist.
 */
asset_system::AssetCatalog &library_ensure_catalogs_in_path(
    asset_system::AssetLibrary &library, const asset_system::AssetCatalogPath &path);

AssetLibraryReference user_library_to_library_ref(const bUserAssetLibrary &user_library);

/**
 * Call after changes to an asset library have been made to reflect the changes in the UI.
 */
void refresh_asset_library(const bContext *C, const AssetLibraryReference &library_ref);
void refresh_asset_library(const bContext *C, const bUserAssetLibrary &user_library);
void refresh_asset_library_from_asset(const bContext *C,
                                      const asset_system::AssetRepresentation &asset);

}  // namespace ed::asset
}  // namespace blender
