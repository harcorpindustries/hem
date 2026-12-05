# Source dependencies fetched at configure time (pinned).
include(FetchContent)

# Download a single file once (pinned URL).
function(hem_download url dst)
  if(NOT EXISTS "${dst}")
    file(DOWNLOAD "${url}" "${dst}.part" STATUS _st TLS_VERIFY ON)
    list(GET _st 0 _code)
    if(NOT _code EQUAL 0)
      file(REMOVE "${dst}.part")
      message(FATAL_ERROR "download failed: ${url}: ${_st}")
    endif()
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
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(glfw)

  # Nuklear (immediate-mode UI, single header)
  set(HEM_NUKLEAR_TAG "v4.13.4")
  set(HEM_NUKLEAR_DIR "${HEM_DEPS_DIR}/nuklear-${HEM_NUKLEAR_TAG}")
  hem_download("https://raw.githubusercontent.com/Immediate-Mode-UI/Nuklear/${HEM_NUKLEAR_TAG}/nuklear.h"
               "${HEM_NUKLEAR_DIR}/nuklear.h")

  # JetBrains Mono (SIL OFL 1.1) - UI font, embedded into the binary
  set(HEM_FONT_TAG "v2.304")
  set(HEM_FONT_FILE "${HEM_DEPS_DIR}/fonts-${HEM_FONT_TAG}/JetBrainsMono-Regular.ttf")
  hem_download("https://raw.githubusercontent.com/JetBrains/JetBrainsMono/${HEM_FONT_TAG}/fonts/ttf/JetBrainsMono-Regular.ttf"
               "${HEM_FONT_FILE}")
  hem_download("https://raw.githubusercontent.com/JetBrains/JetBrainsMono/${HEM_FONT_TAG}/OFL.txt"
               "${HEM_DEPS_DIR}/fonts-${HEM_FONT_TAG}/OFL.txt")

  # Inter (SIL OFL 1.1) - UI sans-serif, static TTF from the release archive
  set(HEM_INTER_TAG "v4.1")
  set(HEM_INTER_DIR "${HEM_DEPS_DIR}/inter-${HEM_INTER_TAG}")
  if(NOT EXISTS "${HEM_INTER_DIR}/Inter-Regular.ttf")
    hem_download("https://github.com/rsms/inter/releases/download/${HEM_INTER_TAG}/Inter-4.1.zip"
                 "${HEM_DEPS_DIR}/Inter-4.1.zip")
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
if(NOT EXISTS "${HEM_STB_DIR}/stb_image_write.h")
  file(DOWNLOAD
    "https://raw.githubusercontent.com/nothings/stb/${HEM_STB_COMMIT}/stb_image_write.h"
    "${HEM_STB_DIR}/stb_image_write.h" STATUS _st TLS_VERIFY ON)
  list(GET _st 0 _code)
  if(NOT _code EQUAL 0)
    file(REMOVE "${HEM_STB_DIR}/stb_image_write.h")
    message(FATAL_ERROR "stb_image_write download failed: ${_st}")
  endif()
endif()

# cJSON (scene files). Only cJSON.c is compiled; its own CMake project is not used.
FetchContent_Declare(cjson
  URL https://github.com/DaveGamble/cJSON/archive/refs/tags/v1.7.19.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR _hem_no_cmake)
FetchContent_MakeAvailable(cjson)
add_library(hem_cjson STATIC "${cjson_SOURCE_DIR}/cJSON.c")
target_include_directories(hem_cjson SYSTEM PUBLIC "${cjson_SOURCE_DIR}")
set_target_properties(hem_cjson PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
  target_compile_definitions(hem_cjson PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
