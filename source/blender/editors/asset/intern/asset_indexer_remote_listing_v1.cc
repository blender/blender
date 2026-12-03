/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edasset
 */

#include <fmt/format.h>

#include "BLI_assert.hh"
#include "BLI_fileops.hh"
#include "BLI_path_utils.hh"
#include "BLI_serialize.hh"
#include "BLI_set.hh"
#include "BLI_string_ref.hh"
#include "BLI_vector.hh"

#include "BKE_asset.hh"
#include "BKE_idtype.hh"

#include "BLT_translation.hh"

#include "CLG_log.h"

#include "ED_asset_indexer.hh"

#include "AS_remote_library.hh"

#include "asset_index.hh"
#include "asset_indexer_remote_file_status.hh"
#include "asset_indexer_remote_listing.hh"

static CLG_LogRef LOG = {"asset.remote_listing"};

namespace blender::ed::asset::index {

using namespace blender::io::serialize;

/* -------------------------------------------------------------------- */
/** \name Remote asset listing page
 * \{ */

struct AssetLibraryListingPageV1 {
  static ReadingResult<> read_asset_entries(const StringRefNull listing_root_dirpath,
                                            const StringRefNull filepath,
                                            RemoteListingEntryProcessFn process_fn);
};

/**
 * Parse the string as "major.minor" version, returning (major*100 + minor).
 * This can then be compared to BLENDER_VERSION from BKE_blender_version.h.
 */
static std::optional<int> blender_version_from_string(const blender::StringRef str)
{
  const int64_t dot = str.find('.');
  if (dot == blender::StringRef::not_found) {
    return {};
  }
  int major, minor;
  const blender::StringRef major_str = str.substr(0, dot);
  const blender::StringRef minor_str = str.substr(dot + 1);
  if (std::from_chars(major_str.begin(), major_str.end(), major).ec != std::errc() ||
      std::from_chars(minor_str.begin(), minor_str.end(), minor).ec != std::errc())
  {
    return {};
  }
  if (major < 0 || minor < 0 || minor >= 100) {
    return {};
  }
  return major * 100 + minor;
}

/**
 * Extracts `bl_versions.min` and `bl_versions.until`.
 * \return a failure when the required `bl_versions.min` isn't present, or parsing the versions
 *     failed.
 */
static ReadingResult<> blender_version_extract(const DictionaryValue &asset_dictionary,
                                               std::optional<int> *r_min_version,
                                               std::optional<int> *r_until_version)
{
  *r_min_version = std::nullopt;
  *r_until_version = std::nullopt;

  const DictionaryValue *bl_versions_dict = asset_dictionary.lookup_dict("bl_versions");
  if (!bl_versions_dict) {
    return ReadingResult<>::Failure(
        N_("could not read asset Blender versions, 'bl_versions' field not set"));
  }

  /* Check the 'min' field. */
  {
    const std::optional<StringRef> min_opt = bl_versions_dict->lookup_str("min");
    if (!min_opt) {
      return ReadingResult<>::Failure(
          N_("could not read asset Blender versions, 'bl_versions.min' field not set"));
    }

    const std::optional<int> bl_version_min = blender_version_from_string(*min_opt);
    if (!bl_version_min) {
      return ReadingResult<>::Failure(N_(
          "could not read asset Blender versions, 'bl_versions.min' field not in X.Y notation"));
    }
    *r_min_version = bl_version_min;
  }

  /* Check the 'until' field. */
  {
    const std::optional<StringRef> until_opt = bl_versions_dict->lookup_str("until");
    if (!until_opt) {
      /* Fine to be missing, this field is optional. If it is not there, the asset has no maximum
       * version. */
      return ReadingResult<>::Success();
    }

    const std::optional<int> bl_version_until = blender_version_from_string(*until_opt);
    if (!bl_version_until) {
      return ReadingResult<>::Failure(N_(
          "could not read asset Blender versions, 'bl_versions.until' field not in X.Y notation"));
    }
    *r_until_version = bl_version_until;
  }

  return ReadingResult<>::Success();
}

static ReadingResult<RemoteListingAssetEntry> listing_entry_from_asset_dictionary(
    const DictionaryValue &dictionary,
    const Map<std::string, RemoteListingFileEntry> &file_path_to_entry_map)
{
  RemoteListingAssetEntry listing_entry{};

  /* Check the min/until Blender versions first. If the current Blender doesn't match, the entire
   * asset can be ignored, or actively hidden if the asset was already downloaded. */
  ReadingResult<> version_check = blender_version_extract(
      dictionary,
      &listing_entry.online_info.min_version,
      &listing_entry.online_info.until_version);
  if (!version_check.is_success()) {
    return ReadingResult<RemoteListingAssetEntry>::Failure(
        std::move(version_check.failure_reason));
  }

  /* 'id': name of the asset. Required string. */
  const std::optional<StringRefNull> asset_name_opt = dictionary.lookup_str("name");
  if (!asset_name_opt) {
    return ReadingResult<RemoteListingAssetEntry>::Failure(
        N_("could not read asset name, 'name' field not set"));
  }
  const StringRefNull asset_name = *asset_name_opt;
  asset_name.copy_utf8_truncated(listing_entry.datablock_info.name);

  /* 'type': data-block type, must match the #IDTypeInfo.name of the given type. required string.
   */
  if (const std::optional<StringRefNull> idtype_name = dictionary.lookup_str("id_type")) {
    const char *normalized_name = BKE_idtype_name_normalize(idtype_name->c_str());
    if (!normalized_name) {
      /* This could actually be a new asset type that's not supported by this Blender. Just
       * silently ignore it and continue. */
      CLOG_DEBUG(&LOG,
                 N_("could not read type of asset '%s': 'id_type' field is not a valid type (%s)"),
                 asset_name.c_str(),
                 idtype_name->c_str());
      return ReadingResult<RemoteListingAssetEntry>::Success(RemoteListingAssetEntry{});
    }
    listing_entry.idcode = BKE_idtype_idcode_from_name(normalized_name);
  }
  else {
    return ReadingResult<RemoteListingAssetEntry>::Failure(
        fmt::format(N_("could not read type of asset '{:s}', 'type' field not set"), asset_name));
  }

  /* 'files': required list of strings. */
  if (const ArrayValue *file_paths = dictionary.lookup_array("files")) {
    if (file_paths->elements().is_empty()) {
      return ReadingResult<RemoteListingAssetEntry>::Failure(
          fmt::format(N_("asset '{:s}' has no files"), asset_name));
    }
    for (const std::shared_ptr<Value> &file_path_element : file_paths->elements()) {
      asset_system::OnlineAssetFile file = {};

      const io::serialize::StringValue *file_path_string = file_path_element->as_string_value();
      if (!file_path_string) {
        return ReadingResult<RemoteListingAssetEntry>::Failure(fmt::format(
            N_("asset '{:s}' has a non-string entry in its 'files' list"), asset_name));
      }
      file.path = file_path_string->value();
      if (file.path.empty()) {
        /* TODO: use CLOG to have _some_ logging of this dubious empty file
         * entry. But keep going, maybe there's another, non-empty entry. */
        continue;
      }

      /* Look up the file URL and hash from the <files> section of the JSON. */
      if (const RemoteListingFileEntry *file_entry = file_path_to_entry_map.lookup_ptr(file.path))
      {
        file.url = file_entry->download_url;
        file.size_in_bytes = file_entry->size_in_bytes;
      }
      else {
        return ReadingResult<RemoteListingAssetEntry>::Failure(
            fmt::format(N_("asset '{:s}' references unknown file '{:s}'"), asset_name, file.path));
      }

      listing_entry.online_info.files.append(file);
    }
  }
  else {
    return ReadingResult<RemoteListingAssetEntry>::Failure(
        fmt::format(N_("asset '{:s}' has no 'files' field"), asset_name));
  }

  /* 'thumbnail': URL and hash of the preview image. */
  listing_entry.online_info.preview_url = ed::asset::index::parse_url_with_hash_dict(
      dictionary.lookup_dict("thumbnail"));

  /* 'metadata': optional dictionary. If all the metadata fields are empty, this can be left out of
   * the listing. Default metadata will then be allocated, with all fields empty/0. */
  const DictionaryValue *metadata_dict = dictionary.lookup_dict("meta");
  listing_entry.datablock_info.asset_data = metadata_dict ?
                                                asset_metadata_from_dictionary(*metadata_dict) :
                                                BKE_asset_metadata_create();
  listing_entry.datablock_info.free_asset_data = true;

  return ReadingResult<RemoteListingAssetEntry>::Success(std::move(listing_entry));
}

static ReadingResult<RemoteListingFileEntry> listing_file_from_asset_dictionary(
    const DictionaryValue &dictionary)
{
  RemoteListingFileEntry file_entry{};

  /* Path is mandatory. */
  if (const std::optional<StringRefNull> path = dictionary.lookup_str("path")) {
    file_entry.local_path = *path;
  }
  else {
    return ReadingResult<RemoteListingFileEntry>::Failure(
        N_("Error reading asset listing file entry, skipping. Reason: found a file without 'path' "
           "field"));
  }

  /* Hash is mandatory. */
  if (const std::optional<StringRefNull> hash = dictionary.lookup_str("hash")) {
    file_entry.download_url.hash = *hash;
  }
  else {
    return ReadingResult<RemoteListingFileEntry>::Failure(fmt::format(
        N_("Error reading asset listing file entry, skipping. Reason: found a file ({:s}) without "
           "'hash' field"),
        file_entry.local_path.c_str()));
  }

  /* Size is mandatory. */
  if (const std::optional<int64_t> size_in_bytes = dictionary.lookup_int("size_in_bytes")) {
    file_entry.size_in_bytes = *size_in_bytes;
  }
  else {
    return ReadingResult<RemoteListingFileEntry>::Failure(fmt::format(
        N_("Error reading asset listing file entry, skipping. Reason: found a file ({:s}) without "
           "'size_in_bytes' field"),
        file_entry.local_path.c_str()));
  }

  /* URL is optional, and defaults to the local path. That's handled in Python
   * (see `download_asset()` in `asset_downloader.py`) so here we can just use
   * an empty string to indicate "no URL". */
  file_entry.download_url.url = dictionary.lookup_str("url").value_or("");

  return ReadingResult<RemoteListingFileEntry>::Success(std::move(file_entry));
}

static ReadingResult<> listing_entries_from_root(const StringRefNull listing_root_dirpath,
                                                 const DictionaryValue &value,
                                                 const RemoteListingEntryProcessFn process_fn)
{
  const ArrayValue *assets = value.lookup_array("assets");
  BLI_assert(assets != nullptr);
  if (assets == nullptr) {
    return ReadingResult<>::Failure(N_("no assets listed"));
  }

  /* Build a mapping from local file path to its file info. */
  const ArrayValue *files = value.lookup_array("files");
  BLI_assert(files != nullptr);
  if (files == nullptr) {
    /* The 'files' section is mandatory in the OpenAPI schema. */
    return ReadingResult<>::Failure(
        N_("error reading asset listing, page file has no files section"));
  }

  Vector<std::string> warnings;
  Map<std::string, RemoteListingFileEntry> path_to_file_info;
  for (const std::shared_ptr<Value> &file_element : files->elements()) {
    ReadingResult<RemoteListingFileEntry> file_result = listing_file_from_asset_dictionary(
        *file_element->as_dictionary_value());
    if (file_result.is_failure()) {
      warnings.append(std::move(file_result.failure_reason));
      continue;
    }
    if (file_result.is_cancelled()) {
      return ReadingResult<>::Cancelled();
    }
    BLI_assert(file_result.is_success());
    RemoteListingFileEntry &file_entry = *file_result;
    if (file_entry.local_path.empty()) {
      continue;
    }
    std::string local_path = file_entry.local_path; /* Make a copy before std::moving. */
    path_to_file_info.add_overwrite(local_path, std::move(file_entry));
  }

  /* Store whether asset files match their listing's hash or not. */
  FileStatusChecker file_status_checker(listing_root_dirpath);

  /* Convert the assets into RemoteListingAssetEntry objects. */
  for (const std::shared_ptr<Value> &asset_element : assets->elements()) {
    ReadingResult<RemoteListingAssetEntry> result = listing_entry_from_asset_dictionary(
        *asset_element->as_dictionary_value(), path_to_file_info);
    if (result.is_failure()) {
      if (!result.failure_reason.empty()) {
        warnings.append(std::move(result.failure_reason));
      }
      continue;
    }

    RemoteListingAssetEntry &entry = *result;
    if (entry.is_empty()) {
      continue;
    }

    /* Check the up-to-dateness of the asset's files. */
    /* TODO: this has to change when Blender starts supporting multi-file assets. */
    {
      const StringRef asset_file = entry.online_info.asset_file();
      RemoteListingFileEntry *file_entry = path_to_file_info.lookup_ptr(asset_file);
      BLI_assert_msg(file_entry, "Assets without file info should have been filtered out by now");
      entry.remote_file_status = file_status_checker.remote_file_status(*file_entry);
    }

    if (!process_fn(entry)) {
      return ReadingResult<>::Cancelled();
    }
  }

  ReadingResult<> overall_result = ReadingResult<>::Success();
  overall_result.warnings.extend(std::move(warnings));
  return overall_result;
}

ReadingResult<> AssetLibraryListingPageV1::read_asset_entries(
    const StringRefNull listing_root_dirpath,
    const StringRefNull filepath,
    const RemoteListingEntryProcessFn process_fn)
{
  if (!BLI_exists(filepath.c_str())) {
    return ReadingResult<>::Failure(fmt::format(N_("file does not exist: {:s}"), filepath));
  }

  const std::unique_ptr<Value> contents = read_contents(filepath);
  if (!contents) {
    return ReadingResult<>::Failure(fmt::format(N_("file is empty: {:s}"), filepath));
  }

  const DictionaryValue *root = contents->as_dictionary_value();
  if (!root) {
    return ReadingResult<>::Failure(
        fmt::format(N_("file is not a JSON dictionary: {:s}"), filepath));
  }

  return listing_entries_from_root(listing_root_dirpath, *root, process_fn);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Remote asset listing
 *
 * Sort of an index file listing the individual page files and meta information about the asset
 * listing (such as the count of assets).
 *
 * \{ */

struct AssetLibraryListingV1 {
  /** File paths to the individual asset listing files containing the assets, relative to \a
   * root_dirpath. */
  Vector<std::string> page_rel_paths;

  static std::optional<AssetLibraryListingV1> read(const StringRefNull listing_filepath);
};

std::optional<AssetLibraryListingV1> AssetLibraryListingV1::read(
    const StringRefNull listing_filepath)
{
  if (!BLI_exists(listing_filepath.c_str())) {
    /** TODO report error message? */
    return {};
  }

  const std::unique_ptr<Value> contents = read_contents(listing_filepath);
  if (!contents) {
    /** TODO report error message? */
    return {};
  }

  const DictionaryValue *root = contents->as_dictionary_value();
  if (!root) {
    /** TODO report error message? */
    return {};
  }

  const ArrayValue *entries = root->lookup_array("pages");
  BLI_assert(entries != nullptr);
  if (entries == nullptr) {
    return {};
  }

  AssetLibraryListingV1 listing;

  int i = 0;
  for (const std::shared_ptr<Value> &element : entries->elements()) {
    const std::optional<asset_system::URLWithHash> page_info = parse_url_with_hash_dict(
        element->as_dictionary_value());
    if (!page_info) {
      printf("Error reading asset listing page path at index %i in %s - ignoring\n",
             i,
             listing_filepath.c_str());
      i++;
      continue;
    }
    listing.page_rel_paths.append(std::move(page_info->url));
    i++;
  }

  return listing;
}

/** \} */

ReadingResult<> read_remote_listing_v1(const StringRefNull listing_root_dirpath,
                                       const RemoteListingEntryProcessFn process_fn,
                                       const RemoteListingWaitForPagesFn wait_fn,
                                       const std::optional<Timestamp> ignore_before_timestamp)
{
  /* Version 1 asset indices are always stored in this path by RemoteAssetListingDownloader. */
  constexpr const char *asset_index_relpath = "_v1/asset-index.processed.json";

  char asset_index_abspath[FILE_MAX];
  BLI_path_join(asset_index_abspath,
                sizeof(asset_index_abspath),
                listing_root_dirpath.c_str(),
                asset_index_relpath);

  if (ignore_before_timestamp) {
    std::optional<bool> is_older = file_older_than_timestamp(asset_index_abspath,
                                                             *ignore_before_timestamp);
    if (!is_older) {
      return ReadingResult<>::Failure(
          fmt::format(N_("Couldn't find index file {:s}"), asset_index_abspath));
    }
    /* TODO the .processed.json file doesn't get touched by the downloader to indicate it's up to
     * date. Should this be done, or should we just note compare the timestamps for meta-files? The
     * downloader notifies about them being in place already anyway. */
    // if (*is_older) {
    //   CLOG_ERROR(&LOG, "Index file too old %s\n", asset_index_abspath);
    //   return {};
    // }
  }

  const std::optional<AssetLibraryListingV1> listing = AssetLibraryListingV1::read(
      asset_index_abspath);
  if (!listing) {
    return ReadingResult<>::Failure(
        fmt::format(N_("Couldn't read V1 listing from {:s}"), asset_index_abspath));
  }

  Set<StringRef> done_pages;
  char filepath[FILE_MAX];

  // TODO should we have some timeout here too? Like timeout after 30 seconds without a new page?

  Vector<std::string> warnings;
  while (true) {
    for (const std::string &page_path : listing->page_rel_paths) {
      if (done_pages.contains(page_path)) {
        continue;
      }

      BLI_path_join(filepath, sizeof(filepath), listing_root_dirpath.c_str(), page_path.c_str());
      if (wait_fn) {
        if (!BLI_exists(filepath)) {
          continue;
        }
        if (ignore_before_timestamp &&
            file_older_than_timestamp(filepath, *ignore_before_timestamp).value_or(true))
        {
          CLOG_DEBUG(&LOG, "Ignoring old listing file %s - waiting for a new version\n", filepath);
          continue;
        }
      }

      ReadingResult page_result = AssetLibraryListingPageV1::read_asset_entries(
          listing_root_dirpath, filepath, process_fn);
      done_pages.add(page_path);
      if (page_result.is_cancelled()) {
        return page_result;
      }
      if (page_result.is_failure()) {
        printf("Couldn't read V1 listing from %s%c%s: %s\n",
               listing_root_dirpath.c_str(),
               SEP,
               page_path.c_str(),
               page_result.failure_reason.c_str());
        return page_result;
      }
      BLI_assert(page_result.is_success());

      /* Gather per-page warnings into the overall result. */
      if (page_result.has_warnings()) {
        warnings.extend(std::move(page_result.warnings));
      }
    }

    BLI_assert(done_pages.size() <= listing->page_rel_paths.size());
    if (done_pages.size() >= listing->page_rel_paths.size()) {
      break;
    }
    if (!wait_fn) {
      break;
    }
    if (!wait_fn()) {
      return ReadingResult<>::Cancelled();
    }
  }

  /* Return a success, with all the warnings. */
  ReadingResult<> result = ReadingResult<>::Success();
  result.warnings.extend(std::move(warnings));
  return result;
}

}  // namespace blender::ed::asset::index
