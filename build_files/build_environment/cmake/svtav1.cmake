# SPDX-FileCopyrightText: 2026 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later

set(SVTAV1_EXTRA_ARGS
  -DBUILD_SHARED_LIBS=OFF
  -DBUILD_APPS=OFF
  -DBUILD_TESTING=OFF
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  -DCMAKE_INSTALL_LIBDIR=lib
  # FFmpeg and Blender may link this archive with a different toolchain.
  -DSVT_AV1_LTO=OFF
)
set(SVTAV1_CMAKE_FLAGS ${DEFAULT_CMAKE_FLAGS})

if(BLENDER_PLATFORM_WINDOWS_ARM)
  # SVT's SIMD implementations require Clang on Windows ARM64.
  list(APPEND SVTAV1_EXTRA_ARGS
    -DCMAKE_C_COMPILER=${LIBDIR}/llvm/bin/clang-cl.exe
    -DCMAKE_CXX_COMPILER=${LIBDIR}/llvm/bin/clang-cl.exe
    -DCMAKE_ASM_FLAGS=--target=arm64-pc-windows-msvc
    -DCMAKE_C_FLAGS_INIT=--target=arm64-pc-windows-msvc
    -DCMAKE_CXX_FLAGS_INIT=--target=arm64-pc-windows-msvc
    # CMake's default ProgramDatabase setting is unsupported by the assembler.
    -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=
    # SVT hardcodes GCC-style -march flags for these extensions, which clang-cl
    # does not accept. Keep baseline NEON only.
    -DENABLE_ARM_CRC32=OFF
    -DENABLE_NEON_DOTPROD=OFF
    -DENABLE_NEON_I8MM=OFF
    -DENABLE_SVE=OFF
    -DENABLE_SVE2=OFF
  )
elseif(WIN32)
  # Set the baseline before SVT adds AVX2 and AVX-512 flags to its specialized code.
  string(REPLACE " /arch:SSE4.2" "" SVTAV1_CMAKE_FLAGS "${SVTAV1_CMAKE_FLAGS}")
  list(APPEND SVTAV1_EXTRA_ARGS
    -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
    -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DCMAKE_C_FLAGS_INIT=/arch:SSE4.2
    -DCMAKE_CXX_FLAGS_INIT=/arch:SSE4.2
    -DCMAKE_ASM_NASM_COMPILER=${NASM_PATH}
  )
elseif(NOT BLENDER_PLATFORM_ARM)
  list(APPEND SVTAV1_EXTRA_ARGS
    -DCMAKE_ASM_NASM_COMPILER=${LIBDIR}/nasm/bin/nasm
  )
endif()

ExternalProject_Add(external_svtav1
  URL file://${PACKAGE_DIR}/${SVTAV1_FILE}
  URL_HASH ${SVTAV1_HASH_TYPE}=${SVTAV1_HASH}
  DOWNLOAD_DIR ${DOWNLOAD_DIR}
  PREFIX ${BUILD_DIR}/svtav1
  CMAKE_GENERATOR ${PLATFORM_ALT_GENERATOR}

  PATCH_COMMAND
    ${PATCH_CMD} --verbose -p 1 -N -d
      <SOURCE_DIR> <
      ${PATCH_DIR}/svtav1_log_level.diff

  CMAKE_ARGS
    -DCMAKE_INSTALL_PREFIX=${LIBDIR}/svtav1
    ${SVTAV1_CMAKE_FLAGS}
    ${SVTAV1_EXTRA_ARGS}

  INSTALL_DIR ${LIBDIR}/svtav1
)

if(BLENDER_PLATFORM_WINDOWS_ARM)
  add_dependencies(external_svtav1 external_llvm)
elseif(NOT WIN32)
  if(NOT BLENDER_PLATFORM_ARM)
    add_dependencies(external_svtav1 external_nasm)
  endif()
  harvest(external_svtav1 svtav1/lib ffmpeg/lib "*.a")
endif()
