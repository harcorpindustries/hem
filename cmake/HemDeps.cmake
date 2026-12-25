# Source dependencies fetched at configure time (pinned).
include(FetchContent)

# Download a single file once (pinned URL) and check it against its SHA-256, also when it is
# already in the download cache, so a replaced upstream file or a tampered cache fails the
# configure instead of being built in.
function(hem_download url dst sha256)
  if(EXISTS "${dst}")
    file(SHA256 "${dst}" _have)
    if(NOT _have STREQUAL "${sha256}")
      message(STATUS "hash mismatch in the cache, downloading again: ${dst}")
      file(REMOVE "${dst}")
    endif()
  endif()
  if(NOT EXISTS "${dst}")
    # Up to four tries, 5, 15 and 45 s apart: file hosts sometimes answer a single request with
    # an HTTP error (seen on CI runners), and one bad answer should not fail the configure.
    set(_wait 5)
    foreach(_try RANGE 1 4)
      # The hash is checked here rather than with EXPECTED_HASH, which makes a failed transfer a
      # hard error before STATUS can be read.
      file(DOWNLOAD "${url}" "${dst}.part" STATUS _st TLS_VERIFY ON)
      list(GET _st 0 _code)
      if(_code EQUAL 0)
        file(SHA256 "${dst}.part" _got)
        if(_got STREQUAL "${sha256}")
          break()
        endif()
        set(_st "hash mismatch: got ${_got}")
      endif()
      file(REMOVE "${dst}.part")
      if(_try EQUAL 4)
        message(FATAL_ERROR "download failed or hash mismatch after 4 tries: ${url}: ${_st}")
      endif()
      message(STATUS "download try ${_try} failed (${_st}), trying again in ${_wait} s: ${url}")
      execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep ${_wait})
      math(EXPR _wait "${_wait} * 3")
    endforeach()
    file(RENAME "${dst}.part" "${dst}")
  endif()
endfunction()


# GLFW (windowing) - only for the desktop app.
if(HEM_BUILD_APP)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(glfw
    URL https://github.com/glfw/glfw/releases/download/3.4/glfw-3.4.zip
    URL_HASH SHA256=b5ec004b2712fd08e8861dc271428f048775200a2df719ccf575143ba749a3e9
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(glfw)

  # Nuklear (immediate-mode UI, single header)
  set(HEM_NUKLEAR_TAG "v4.13.4")
  set(HEM_NUKLEAR_DIR "${HEM_DEPS_DIR}/nuklear-${HEM_NUKLEAR_TAG}")
  hem_download("https://raw.githubusercontent.com/Immediate-Mode-UI/Nuklear/${HEM_NUKLEAR_TAG}/nuklear.h"
               "${HEM_NUKLEAR_DIR}/nuklear.h"
               96f1383bebb3c0a7eb167a79d3b614c1550dc280f6ba810d3a99f6f9f87409c1)

  # JetBrains Mono (SIL OFL 1.1) - UI font, embedded into the binary
  set(HEM_FONT_TAG "v2.304")
  set(HEM_FONT_FILE "${HEM_DEPS_DIR}/fonts-${HEM_FONT_TAG}/JetBrainsMono-Regular.ttf")
  hem_download("https://raw.githubusercontent.com/JetBrains/JetBrainsMono/${HEM_FONT_TAG}/fonts/ttf/JetBrainsMono-Regular.ttf"
               "${HEM_FONT_FILE}"
               a0bf60ef0f83c5ed4d7a75d45838548b1f6873372dfac88f71804491898d138f)
  hem_download("https://raw.githubusercontent.com/JetBrains/JetBrainsMono/${HEM_FONT_TAG}/OFL.txt"
               "${HEM_DEPS_DIR}/fonts-${HEM_FONT_TAG}/OFL.txt"
               30f0c136e3c88e422d0791acd97238870f9054a9729bc34cf2ff0d4ed8cac4ad)

  # Inter (SIL OFL 1.1) - UI sans-serif, static TTF from the release archive
  set(HEM_INTER_TAG "v4.1")
  set(HEM_INTER_DIR "${HEM_DEPS_DIR}/inter-${HEM_INTER_TAG}")
  if(NOT EXISTS "${HEM_INTER_DIR}/Inter-Regular.ttf")
    hem_download("https://github.com/rsms/inter/releases/download/${HEM_INTER_TAG}/Inter-4.1.zip"
                 "${HEM_DEPS_DIR}/Inter-4.1.zip"
                 9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e)
    file(ARCHIVE_EXTRACT INPUT "${HEM_DEPS_DIR}/Inter-4.1.zip"
         DESTINATION "${HEM_DEPS_DIR}/inter-extract"
         PATTERNS "*Inter-Regular.ttf" "*Inter-Medium.ttf" "*LICENSE.txt")
    file(GLOB_RECURSE _inter_reg "${HEM_DEPS_DIR}/inter-extract/*Inter-Regular.ttf")
    file(GLOB_RECURSE _inter_med "${HEM_DEPS_DIR}/inter-extract/*Inter-Medium.ttf")
    file(GLOB_RECURSE _inter_lic "${HEM_DEPS_DIR}/inter-extract/*LICENSE.txt")
    if(NOT _inter_reg OR NOT _inter_med)
      message(FATAL_ERROR "Inter TTF files not found in the release archive")
    endif()
    list(GET _inter_reg 0 _inter_reg)
    list(GET _inter_med 0 _inter_med)
    file(MAKE_DIRECTORY "${HEM_INTER_DIR}")
    file(COPY_FILE "${_inter_reg}" "${HEM_INTER_DIR}/Inter-Regular.ttf")
    file(COPY_FILE "${_inter_med}" "${HEM_INTER_DIR}/Inter-Medium.ttf")
    if(_inter_lic)
      list(GET _inter_lic 0 _inter_lic)
      file(COPY_FILE "${_inter_lic}" "${HEM_INTER_DIR}/OFL.txt")
    endif()
  endif()
endif()

# stb_image_write (single header, PNG output).
set(HEM_STB_COMMIT "6b5799bae8a1fe3792691ef4b72ae26434c3e799")
set(HEM_STB_DIR "${HEM_DEPS_DIR}/stb-${HEM_STB_COMMIT}")
hem_download("https://raw.githubusercontent.com/nothings/stb/${HEM_STB_COMMIT}/stb_image_write.h"
             "${HEM_STB_DIR}/stb_image_write.h"
             5d89edc8bffd848f3e138b2a1dbec67aadbed591894bde16ade7c83dc233af9b)
# stb_image (PNG input: the brand images the app draws), same pinned commit.
hem_download("https://raw.githubusercontent.com/nothings/stb/${HEM_STB_COMMIT}/stb_image.h"
             "${HEM_STB_DIR}/stb_image.h"
             dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020)

# cJSON (scene files). Only cJSON.c is compiled; its own CMake project is not used.
FetchContent_Declare(cjson
  URL https://github.com/DaveGamble/cJSON/archive/refs/tags/v1.7.19.tar.gz
  URL_HASH SHA256=7fa616e3046edfa7a28a32d5f9eacfd23f92900fe1f8ccd988c1662f30454562
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR _hem_no_cmake)
FetchContent_MakeAvailable(cjson)
add_library(hem_cjson STATIC "${cjson_SOURCE_DIR}/cJSON.c")
target_include_directories(hem_cjson SYSTEM PUBLIC "${cjson_SOURCE_DIR}")
set_target_properties(hem_cjson PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
  target_compile_definitions(hem_cjson PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# Zstandard (project files, docs/hem-format.md). BSD-3-Clause (zstd is dual-licensed BSD or
# GPLv2; HEM uses it under the BSD licence). Only the library's C sources for compression and
# decompression are compiled: no assembly, no legacy formats, no dictionary builder, and its
# own CMake project is not used.
set(HEM_ZSTD_VERSION "1.6.0")
FetchContent_Declare(zstd
  URL https://github.com/facebook/zstd/releases/download/v1.6.0/zstd-1.6.0.tar.gz
  URL_HASH SHA256=2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR _hem_no_cmake)
FetchContent_MakeAvailable(zstd)
file(GLOB _hem_zstd_sources
  "${zstd_SOURCE_DIR}/lib/common/*.c"
  "${zstd_SOURCE_DIR}/lib/compress/*.c"
  "${zstd_SOURCE_DIR}/lib/decompress/*.c")
list(SORT _hem_zstd_sources)
add_library(hem_zstd STATIC ${_hem_zstd_sources})
target_include_directories(hem_zstd SYSTEM PUBLIC "${zstd_SOURCE_DIR}/lib")
target_compile_definitions(hem_zstd PRIVATE
  ZSTD_DISABLE_ASM=1 ZSTD_LEGACY_SUPPORT=0 ZSTD_NO_TRACE=1 XXH_NAMESPACE=HEM_ZSTD_)
set_target_properties(hem_zstd PROPERTIES POSITION_INDEPENDENT_CODE ON)
