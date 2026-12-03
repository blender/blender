# SPDX-FileCopyrightText: 2022-2023 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later

if(BLENDER_PLATFORM_WINDOWS_ARM)
  # Use Blender's LLVM for ARM64 intrinsics, keeping runtime CPU detection.
  # SVE/SVE2 are left off as they gave no measurable benefit.
  set(AOM_LLVM_ROOT ${LIBDIR}/llvm)
  set(AOM_EXTRA_ARGS_WIN32
    ${DEFAULT_CMAKE_FLAGS}
    -DAOM_TARGET_CPU=arm64
    -DCMAKE_C_COMPILER=${AOM_LLVM_ROOT}/bin/clang-cl.exe
    -DCMAKE_CXX_COMPILER=${AOM_LLVM_ROOT}/bin/clang-cl.exe
    -DCMAKE_C_COMPILER_TARGET=arm64-pc-windows-msvc
    -DCMAKE_CXX_COMPILER_TARGET=arm64-pc-windows-msvc
    -DCMAKE_AR=${AOM_LLVM_ROOT}/bin/llvm-lib.exe
    -DCMAKE_LINKER=${AOM_LLVM_ROOT}/bin/lld-link.exe
    # clang-cl needs /clang: for AOM's per-source -march options.
    -DAOM_ARM_CRC32_FLAG=/clang:-march=armv8-a+crc
    -DAOM_NEON_DOTPROD_FLAG=/clang:-march=armv8.2-a+dotprod
    -DAOM_NEON_I8MM_FLAG=/clang:-march=armv8.2-a+dotprod+i8mm
    -DENABLE_SVE=OFF
    -DENABLE_SVE2=OFF
  )
else()
  set(AOM_CMAKE_FLAGS ${DEFAULT_CMAKE_FLAGS})
endif()

set(AOM_EXTRA_ARGS
  # dav1d handles AV1 decoding for ffmpeg and libheif
  -DCONFIG_AV1_DECODER=0
  -DCONFIG_AV1_ENCODER=1
  -DENABLE_TESTDATA=OFF
  -DENABLE_TESTS=OFF
  -DENABLE_TOOLS=OFF
  -DENABLE_APPS=OFF
  -DENABLE_EXAMPLES=OFF
  -DBUILD_SHARED_LIBS=ON
  ${AOM_EXTRA_ARGS_WIN32}
)
if(WIN32 AND NOT BLENDER_PLATFORM_WINDOWS_ARM)
  list(APPEND AOM_EXTRA_ARGS -DCMAKE_ASM_NASM_COMPILER=${NASM_PATH})
endif()

if(WIN32)
  # This is slightly different from all other deps in the way that
  # aom uses cmake as a build system, but still needs the environment setup
  # to include perl so we manually setup the environment and call
  # cmake directly for the configure, build and install commands.

  ExternalProject_Add(external_aom
    URL file://${PACKAGE_DIR}/${AOM_FILE}
    DOWNLOAD_DIR ${DOWNLOAD_DIR}
    URL_HASH ${AOM_HASH_TYPE}=${AOM_HASH}
    PREFIX ${BUILD_DIR}/aom

    CONFIGURE_COMMAND ${CONFIGURE_ENV} &&
      cd ${BUILD_DIR}/aom/src/external_aom-build/ &&
      ${CMAKE_COMMAND}
        -DCMAKE_INSTALL_PREFIX=${LIBDIR}/aom
        -G "${PLATFORM_ALT_GENERATOR}"
        ${AOM_CMAKE_FLAGS}
        ${AOM_EXTRA_ARGS}
        ${BUILD_DIR}/aom/src/external_aom/

    BUILD_COMMAND ${CMAKE_COMMAND} --build .
    INSTALL_COMMAND ${CMAKE_COMMAND} --build . --target install
    INSTALL_DIR ${LIBDIR}/aom
  )
  if(BLENDER_PLATFORM_WINDOWS_ARM)
    add_dependencies(external_aom external_llvm)
  endif()
else()
  ExternalProject_Add(external_aom
    URL file://${PACKAGE_DIR}/${AOM_FILE}
    DOWNLOAD_DIR ${DOWNLOAD_DIR}
    URL_HASH ${AOM_HASH_TYPE}=${AOM_HASH}
    CMAKE_GENERATOR ${PLATFORM_ALT_GENERATOR}
    PREFIX ${BUILD_DIR}/aom

    CMAKE_ARGS
      -DCMAKE_INSTALL_PREFIX=${LIBDIR}/aom
      ${AOM_CMAKE_FLAGS}
      ${AOM_EXTRA_ARGS}

    INSTALL_DIR ${LIBDIR}/aom
  )
endif()

if(NOT WIN32)
  harvest(external_aom aom/lib ffmpeg/lib "*.a")
else()
  if(BUILD_MODE STREQUAL Release)
    # aom insists on building a static version even if you
    # do not want it, get rid of it by copying the import lib
    # on top of it, so other projects don't accidentally link
    # the static library.
    ExternalProject_Add_Step(external_aom after_install
      COMMAND ${CMAKE_COMMAND} -E copy
        ${LIBDIR}/aom/lib/aom_dll.lib
        ${LIBDIR}/aom/lib/aom.lib
      COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${LIBDIR}/aom/
        ${HARVEST_TARGET}/aom/
      DEPENDEES install
    )
  else()
    ExternalProject_Add_Step(external_aom after_install
      COMMAND ${CMAKE_COMMAND} -E copy
        ${LIBDIR}/aom/lib/aom_dll.lib
        ${LIBDIR}/aom/lib/aom.lib
      DEPENDEES install
    )
  endif()
endif()
