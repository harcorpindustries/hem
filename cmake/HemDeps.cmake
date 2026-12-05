# Source dependencies fetched at configure time (pinned).
include(FetchContent)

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
