/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include <string>

#include "BLI_implicit_sharing.hh"
#include "BLI_implicit_sharing_ptr.hh"
#include "BLI_map.hh"

#pragma once

namespace blender::compositor {

class MetaData;

using MetaDataPtr = ImplicitSharingPtr<MetaData>;

/* ------------------------------------------------------------------------------------------------
 * Cryptomatte Meta Data
 *
 * Stores the Cryptomatte meta data as specified in Section 1 "Metadata" in the Cryptomatte
 * specification. The Cryptomatte layer name is not stored because it is determined by the user
 * when saving the result to file. */
struct CryptomatteMetaData {
  std::string hash;
  std::string conversion;
  std::string manifest;
};

/* ------------------------------------------------------------------------------------------------
 * Meta Data
 *
 * Stores extra information about results such as image meta data that can eventually be saved to
 * file. */
class MetaData : public ImplicitSharingMixin {
 public:
  /* The result stores non color data, which is not to be color-managed. */
  bool is_non_color_data = false;
  /* Stores Cryptomatte meta data. This will only be initialized for results that represent
   * Cryptomatte information. See the CryptomatteMetaData structure for more information. */
  CryptomatteMetaData cryptomatte;
  /* Stores custom meta-data fields. */
  Map<std::string, std::string> fields;

 public:
  /* Construct a new MetaData wrapped in an implicit sharing pointer using MEM_new. */
  static MetaDataPtr create();

  /* Copy the meta-data into a new implicitly shared pointer which has a single user and is thus
   * mutable. This method is expected by the implicit sharing pointer mechanism. */
  MetaDataPtr copy() const;

  /* Identifies if the result represents a Cryptomatte layer. This is identified based on whether
   * the Cryptomatte meta data are initialized. */
  bool is_cryptomatte_layer() const;

 private:
  /* Delete self using MEM_delete. */
  void delete_self() override;
};

}  // namespace blender::compositor
