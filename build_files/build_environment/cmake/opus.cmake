# SPDX-FileCopyrightText: 2002-2023 Blender Authors
#
# SPDX-License-Identifier: GPL-2.0-or-later

if(NOT WIN32)
  ExternalProject_Add(external_opus
    URL file://${PACKAGE_DIR}/${OPUS_FILE}
    DOWNLOAD_DIR ${DOWNLOAD_DIR}
    URL_HASH ${OPUS_HASH_TYPE}=${OPUS_HASH}
    PREFIX ${BUILD_DIR}/opus

    CONFIGURE_COMMAND ${CONFIGURE_ENV} &&
      cd ${BUILD_DIR}/opus/src/external_opus/ &&
      ${CONFIGURE_COMMAND}
        --prefix=${LIBDIR}/opus
        --disable-shared
        --enable-static
        --with-pic
        --disable-maintainer-mode

    BUILD_COMMAND ${CONFIGURE_ENV} &&
      cd ${BUILD_DIR}/opus/src/external_opus/ &&
      make -j${MAKE_THREADS}

    INSTALL_COMMAND ${CONFIGURE_ENV} &&
      cd ${BUILD_DIR}/opus/src/external_opus/ &&
      make install

    INSTALL_DIR ${LIBDIR}/opus
  )

  harvest(external_opus opus/lib ffmpeg/lib "*.a")
else()
  set(OPUS_CMAKE_ARGS
    -DOPUS_BUILD_PROGRAMS=OFF
    -DOPUS_BUILD_TESTING=OFF
  )
  if(CMAKE_C_COMPILER_ARCHITECTURE_ID STREQUAL "ARM64")
    # ARM64 guarantees NEON. Opus 1.6.1's runtime dispatch also references DNN
    # functions that are unavailable in the default build.
    list(APPEND OPUS_CMAKE_ARGS -DOPUS_MAY_HAVE_NEON=OFF -DOPUS_PRESUME_NEON=ON)
    if(NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "ARM64")
      # Visual Studio can report the host processor when targeting ARM64.
      list(APPEND OPUS_CMAKE_ARGS -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=ARM64)
    endif()
  endif()

  ExternalProject_Add(external_opus
    URL file://${PACKAGE_DIR}/${OPUS_FILE}
    DOWNLOAD_DIR ${DOWNLOAD_DIR}
    URL_HASH ${OPUS_HASH_TYPE}=${OPUS_HASH}
    PREFIX ${BUILD_DIR}/opus

    CMAKE_ARGS
      -DCMAKE_INSTALL_PREFIX=${LIBDIR}/opus
      ${OPUS_CMAKE_ARGS}

    INSTALL_DIR ${LIBDIR}/opus
  )
endif()
