cmake_minimum_required(VERSION 3.24)

project(hem VERSION 0.2.0 DESCRIPTION "GPU 3D FDTD electromagnetic simulator" LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(HEM_BUILD_APP "Build the interactive desktop application" ON)
option(HEM_BUILD_TESTS "Build tests" ON)
option(HEM_WERROR "Treat warnings as errors" OFF)
option(HEM_SANITIZE "Build with AddressSanitizer + UBSan (GCC/Clang)" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(HemWarnings)
include(HemVersion)
include(HemEmbed)
include(WgpuNative)
include(HemDeps)

# ---------------------------------------------------------------- shaders
hem_embed_files(HEM_SHADER_HEADERS
  shaders/selftest.wgsl
  shaders/backdrop.wgsl
  shaders/fdtd.wgsl
)
add_custom_target(hem_shaders DEPENDS ${HEM_SHADER_HEADERS})

# ---------------------------------------------------------------- core library
add_library(hem_core STATIC
  src/core/log.c
  src/core/version.c
  src/gpu/gpu_context.c
  src/gpu/gpu_selftest.c
  src/scene/scene.c
  src/scene/scene_json.c
  src/fdtd/fdtd_setup.c
  src/fdtd/fdtd_cpu.c
  src/fdtd/fdtd_gpu.c
  src/io/image_png.c
  src/io/out_csv.c
)
add_dependencies(hem_core hem_shaders)
target_include_directories(hem_core
  PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include ${HEM_GENERATED_DIR}
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(hem_core SYSTEM PRIVATE ${HEM_STB_DIR})
target_link_libraries(hem_core PUBLIC wgpu_native PRIVATE hem_cjson)
if(UNIX)
  target_link_libraries(hem_core PUBLIC m)
endif()
hem_set_warnings(hem_core)

# ---------------------------------------------------------------- cli
add_executable(hem-cli src/cli/main_cli.c)
target_include_directories(hem-cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(hem-cli PRIVATE hem_core)
hem_set_warnings(hem-cli)

# ---------------------------------------------------------------- app
if(HEM_BUILD_APP)
  add_executable(hem
    src/app/main_app.c
    src/app/backdrop.c
    src/platform/surface_glfw.c
  )
  target_include_directories(hem PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(hem PRIVATE hem_core glfw)
  if(APPLE)
    target_link_libraries(hem PRIVATE "-framework Cocoa" "-framework QuartzCore" "-framework Metal" objc)
  endif()
  hem_set_warnings(hem)
endif()

# ---------------------------------------------------------------- tests
if(HEM_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
