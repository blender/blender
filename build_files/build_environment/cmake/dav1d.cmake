# SPDX-FileCopyrightText: 2026 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later

set(DAV1D_ENV "")
if(WIN32)
  set(DAV1D_CONFIGURE_ENV cd ${MINGW_PATH} && call ${MINGW_SHELL})
  # Pass these through cmake -E env so cmd.exe does not append the space before
  # && to the tool paths that Meson uses.
  set(DAV1D_ENV
    "CFLAGS=${MINGW_CFLAGS}"
    "LDFLAGS=${MINGW_LDFLAGS}"
  )
  if(BLENDER_PLATFORM_WINDOWS_ARM)
    # Use Clang's integrated assembler for the ARM64 SIMD code.
    list(APPEND DAV1D_ENV
      "CC=${LIBDIR}/llvm/bin/clang-cl.exe"
      "AR=${LIBDIR}/llvm/bin/llvm-ar.exe"
    )
  else()
    list(APPEND DAV1D_ENV "CC=cl")
  endif()
else()
  set(DAV1D_CONFIGURE_ENV ${CONFIGURE_ENV})
  if(NOT BLENDER_PLATFORM_ARM)
    set(DAV1D_ENV "PATH=${LIBDIR}/nasm/bin:$ENV{PATH}")
  endif()
endif()

set(DAV1D_EXTRA_OPTIONS
  # The 16-bit implementation handles both 10-bit and 12-bit AV1.
  -Dbitdepths=8,16
  -Denable_asm=true
  -Denable_tools=false
  -Denable_tests=false
  -Denable_examples=false
  -Denable_docs=false
)
if(WIN32)
  if(BUILD_MODE STREQUAL Debug)
    list(APPEND DAV1D_EXTRA_OPTIONS -Db_vscrt=mdd)
  else()
    list(APPEND DAV1D_EXTRA_OPTIONS -Db_vscrt=md)
  endif()
endif()

ExternalProject_Add(external_dav1d
  URL file://${PACKAGE_DIR}/${DAV1D_FILE}
  URL_HASH ${DAV1D_HASH_TYPE}=${DAV1D_HASH}
  DOWNLOAD_DIR ${DOWNLOAD_DIR}
  PREFIX ${BUILD_DIR}/dav1d

  CONFIGURE_COMMAND ${DAV1D_CONFIGURE_ENV} &&
    ${CMAKE_COMMAND} -E env ${DAV1D_ENV} ${MESON} setup
      --prefix ${LIBDIR}/dav1d
      --libdir lib
      --default-library static
      ${MESON_BUILD_TYPE}
      ${DAV1D_EXTRA_OPTIONS}
      ${BUILD_DIR}/dav1d/src/external_dav1d-build
      ${BUILD_DIR}/dav1d/src/external_dav1d

  BUILD_COMMAND ninja
  INSTALL_COMMAND ninja install
  INSTALL_DIR ${LIBDIR}/dav1d
)

add_dependencies(
  external_dav1d
  external_python
  # Needed for `MESON`.
  external_python_site_packages
)

if(WIN32)
  if(BLENDER_PLATFORM_WINDOWS_ARM)
    add_dependencies(external_dav1d external_llvm)
  endif()
  # Meson installs an MSVC static library with a Unix-style name. FFmpeg's
  # MSVC configure checks expect the conventional .lib name.
  ExternalProject_Add_Step(external_dav1d after_install
    COMMAND ${CMAKE_COMMAND} -E copy
      ${LIBDIR}/dav1d/lib/libdav1d.a
      ${LIBDIR}/dav1d/lib/dav1d.lib
    DEPENDEES install
  )
else()
  if(NOT BLENDER_PLATFORM_ARM)
    add_dependencies(external_dav1d external_nasm)
  endif()
  harvest(external_dav1d dav1d/lib ffmpeg/lib "*.a")
endif()
