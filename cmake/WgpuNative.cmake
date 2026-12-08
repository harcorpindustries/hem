# Fetch the pinned prebuilt wgpu-native release for the host platform and expose
# it as the imported static library target `wgpu_native`.
# Headers are reachable as <webgpu/webgpu.h> and <webgpu/wgpu.h>.

set(HEM_WGPU_VERSION "v29.0.1.1" CACHE STRING "wgpu-native release tag")
set(HEM_DEPS_DIR "${CMAKE_BINARY_DIR}/_deps" CACHE PATH "Download cache for prebuilt deps")

if(APPLE)
  if(CMAKE_OSX_ARCHITECTURES)
    set(_arch "${CMAKE_OSX_ARCHITECTURES}")
  else()
    set(_arch "${CMAKE_SYSTEM_PROCESSOR}")
  endif()
  if(_arch MATCHES "arm64|aarch64")
    set(_plat "macos-aarch64")
  else()
    set(_plat "macos-x86_64")
  endif()
elseif(WIN32)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|aarch64")
    set(_plat "windows-aarch64-msvc")
  else()
    set(_plat "windows-x86_64-msvc")
  endif()
else()
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    set(_plat "linux-aarch64")
  else()
    set(_plat "linux-x86_64")
  endif()
endif()

# SHA-256 of each platform's release archive for HEM_WGPU_VERSION: a replaced upstream asset
# fails the configure instead of being linked in. Update these together with the version.
set(_wgpu_sha_macos-aarch64 a5797a37b1adf720bcd5dcffb291edbbd5b7b14be0a3874c28e6393a655a7a3e)
set(_wgpu_sha_macos-x86_64 8e2f7378548ddd0e2cf21e7d864dda46e953f0af724855a33778b85ead206d41)
set(_wgpu_sha_windows-x86_64-msvc 7e67d7445c42aeb85e30f88930fd8d7d83ee769e3390aeb1ada75ebf3cf78132)
set(_wgpu_sha_windows-aarch64-msvc 4a876421a8c1e5fe72f849b3722214280fe485cb1c56f77f8b0c82414be5b29f)
set(_wgpu_sha_linux-x86_64 95a4d90c071005a98d03eab348beaa6b07e16eb00d1dcdb9f8348f75eb97ec5a)
set(_wgpu_sha_linux-aarch64 015fcdf1dbae82e614a783cc38017e5399ae0927a889fe9b69c9b664bc61b47a)
if(NOT HEM_WGPU_VERSION STREQUAL "v29.0.1.1")
  message(FATAL_ERROR "HEM_WGPU_VERSION changed: update the archive hashes in WgpuNative.cmake")
endif()
set(_wgpu_sha "${_wgpu_sha_${_plat}}")

set(_root "${HEM_DEPS_DIR}/wgpu-native-${HEM_WGPU_VERSION}-${_plat}")
set(_zip "${HEM_DEPS_DIR}/wgpu-${_plat}-${HEM_WGPU_VERSION}.zip")
set(_url "https://github.com/gfx-rs/wgpu-native/releases/download/${HEM_WGPU_VERSION}/wgpu-${_plat}-release.zip")

if(NOT EXISTS "${_root}/.complete")
  message(STATUS "wgpu-native: downloading ${_url}")
  file(DOWNLOAD "${_url}" "${_zip}" STATUS _st TLS_VERIFY ON EXPECTED_HASH SHA256=${_wgpu_sha})
  list(GET _st 0 _code)
  if(NOT _code EQUAL 0)
    file(REMOVE "${_zip}")
    message(FATAL_ERROR "wgpu-native download failed or hash mismatch: ${_st}")
  endif()
  file(REMOVE_RECURSE "${_root}")
  file(ARCHIVE_EXTRACT INPUT "${_zip}" DESTINATION "${_root}")
  file(TOUCH "${_root}/.complete")
endif()

file(GLOB_RECURSE _hdr "${_root}/*webgpu.h")
list(FILTER _hdr EXCLUDE REGEX "/\\.")
list(GET _hdr 0 _hdr)
get_filename_component(_hdr_dir "${_hdr}" DIRECTORY)

if(WIN32)
  file(GLOB_RECURSE _lib "${_root}/*wgpu_native.lib")
  list(FILTER _lib EXCLUDE REGEX "dll\\.lib$")
else()
  file(GLOB_RECURSE _lib "${_root}/*libwgpu_native.a")
endif()
if(NOT _lib)
  message(FATAL_ERROR "wgpu-native static library not found under ${_root}")
endif()
list(GET _lib 0 _lib)
message(STATUS "wgpu-native: ${HEM_WGPU_VERSION} ${_plat}")
message(STATUS "wgpu-native: header dir ${_hdr_dir}")
message(STATUS "wgpu-native: library ${_lib}")

# Shim so code always includes <webgpu/webgpu.h> / <webgpu/wgpu.h> regardless of
# the archive layout.
set(_shim "${CMAKE_BINARY_DIR}/wgpu_shim")
file(MAKE_DIRECTORY "${_shim}/webgpu")
foreach(_h webgpu.h wgpu.h)
  set(_content "#pragma once\n#include \"${_hdr_dir}/${_h}\"\n")
  set(_dst "${_shim}/webgpu/${_h}")
  if(EXISTS "${_dst}")
    file(READ "${_dst}" _old)
  else()
    set(_old "")
  endif()
  if(NOT _old STREQUAL _content)
    file(WRITE "${_dst}" "${_content}")
  endif()
endforeach()

add_library(wgpu_native STATIC IMPORTED GLOBAL)
set_target_properties(wgpu_native PROPERTIES
  IMPORTED_LOCATION "${_lib}"
  INTERFACE_INCLUDE_DIRECTORIES "${_shim};${_hdr_dir}")

if(APPLE)
  set_property(TARGET wgpu_native PROPERTY INTERFACE_LINK_LIBRARIES
    "-framework Metal" "-framework QuartzCore" "-framework CoreFoundation"
    "-framework Foundation" "-framework IOKit" "-framework IOSurface" objc)
elseif(WIN32)
  set_property(TARGET wgpu_native PROPERTY INTERFACE_LINK_LIBRARIES
    d3d12 dxgi d3dcompiler opengl32 ws2_32 userenv bcrypt ntdll propsys
    runtimeobject ole32 oleaut32 user32 advapi32 gdi32 shell32)
else()
  set_property(TARGET wgpu_native PROPERTY INTERFACE_LINK_LIBRARIES dl pthread m)
endif()
