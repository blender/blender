/* SPDX-FileCopyrightText: 2020 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup bli
 */

#include <memory>
#include <optional>

#include "BLI_compiler_attrs.hh"
#include "BLI_string_ref.hh"
#include "BLI_vector.hh"

namespace blender {

/* Memory-mapped file IO that implements all the OS-specific details and error handling. */

struct BLI_mmap_file;

/* Prepares an opened file for memory-mapped IO.
 * May return NULL if the operation fails.
 * Note that this seeks to the end of the file to determine its length. */
BLI_mmap_file *BLI_mmap_open(int fd) ATTR_MALLOC ATTR_WARN_UNUSED_RESULT;

/* Reads length bytes from file at the given offset into dest.
 * Returns whether the operation was successful (may fail when reading beyond the file
 * end or when IO errors occur). */
bool BLI_mmap_read(BLI_mmap_file *file, void *dest, size_t offset, size_t length)
    ATTR_WARN_UNUSED_RESULT ATTR_NONNULL(1);

void *BLI_mmap_get_pointer(BLI_mmap_file *file) ATTR_WARN_UNUSED_RESULT;
size_t BLI_mmap_get_length(const BLI_mmap_file *file) ATTR_WARN_UNUSED_RESULT;
bool BLI_mmap_any_io_error(const BLI_mmap_file *file) ATTR_WARN_UNUSED_RESULT;

void BLI_mmap_free(BLI_mmap_file *file) ATTR_NONNULL(1);

/**
 * A file's contents, memory mapped when possible to avoid copies. Mapping can fail, in which case
 * the file is read into an owned buffer instead.
 */
class FileContents {
  struct MmapFileDeleter {
    void operator()(BLI_mmap_file *file) const
    {
      BLI_mmap_free(file);
    }
  };
  std::unique_ptr<BLI_mmap_file, MmapFileDeleter> mmap_file_;
  Vector<char> buffer_;

 public:
  static std::optional<FileContents> from_path(StringRefNull filepath);
  /** The file descriptor is expected to be positioned at the start of the file. */
  static std::optional<FileContents> from_file_descriptor(int file);

  Span<char> data() const
  {
    if (mmap_file_) {
      return {static_cast<const char *>(BLI_mmap_get_pointer(mmap_file_.get())),
              int64_t(BLI_mmap_get_length(mmap_file_.get()))};
    }
    return buffer_;
  }

  /** Failed reads from a memory mapping return zeros, so check this after using the data. */
  bool any_io_error() const
  {
    return mmap_file_ && BLI_mmap_any_io_error(mmap_file_.get());
  }
};

}  // namespace blender
