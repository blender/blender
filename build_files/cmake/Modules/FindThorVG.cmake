# SPDX-FileCopyrightText: 2026 Blender Authors
#
# SPDX-License-Identifier: BSD-3-Clause

# - Find ThorVG library
# Find the native ThorVG includes and library
# This module defines
#  THORVG_INCLUDE_DIRS, where to find thorvg.h, Set when
#                       ThorVG is found.
#  THORVG_LIBRARIES, libraries to link against to use ThorVG.
#  THORVG_ROOT_DIR, The base directory to search for ThorVG.
#                   This can also be an environment variable.
#  THORVG_FOUND, If false, do not try to use ThorVG.
#
# also defined, but not for general use are
#  THORVG_LIBRARY, where to find the ThorVG library.

# If `THORVG_ROOT_DIR` was defined in the environment, use it.
if(DEFINED THORVG_ROOT_DIR)
  # Pass.
elseif(DEFINED ENV{THORVG_ROOT_DIR})
  set(THORVG_ROOT_DIR $ENV{THORVG_ROOT_DIR})
else()
  set(THORVG_ROOT_DIR "")
endif()

set(_thorvg_SEARCH_DIRS
  ${THORVG_ROOT_DIR}
)

# Upstream installs the header into a version qualified directory, `include/thorvg-1`.
find_path(THORVG_INCLUDE_DIR
  NAMES
    thorvg.h
  HINTS
    ${_thorvg_SEARCH_DIRS}
  PATH_SUFFIXES
    include/thorvg-1
    include
)

find_library(THORVG_LIBRARY
  NAMES
    thorvg-1
    thorvg
  HINTS
    ${_thorvg_SEARCH_DIRS}
  PATH_SUFFIXES
    lib64 lib
)

# handle the QUIETLY and REQUIRED arguments and set THORVG_FOUND to TRUE if
# all listed variables are TRUE
include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(ThorVG DEFAULT_MSG
    THORVG_LIBRARY THORVG_INCLUDE_DIR)

if(THORVG_FOUND)
  set(THORVG_LIBRARIES ${THORVG_LIBRARY})
  set(THORVG_INCLUDE_DIRS ${THORVG_INCLUDE_DIR})
else()
  set(THORVG_FOUND FALSE)
endif()

mark_as_advanced(
  THORVG_INCLUDE_DIR
  THORVG_LIBRARY
)

unset(_thorvg_SEARCH_DIRS)
