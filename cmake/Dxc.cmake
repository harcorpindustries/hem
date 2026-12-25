# DXC, the DirectX Shader Compiler (https://github.com/microsoft/DirectXShaderCompiler), for
# wgpu's Direct3D 12 backend on Windows. Without it wgpu compiles every compute pipeline with
# FXC (d3dcompiler_47.dll), which is many times slower and has no wave (subgroup) operations:
# on an RTX 4090 the GPU tests took five times as long on Direct3D 12 as on Vulkan, nearly all
# of it in compiling pipelines (docs/architecture.md, "Direct3D 12's shader compiler").
#
# The pinned release archive is fetched like wgpu-native and checked against its SHA-256;
# only dxcompiler.dll is used (since DXC 1.8.2502 it signs its output itself, so wgpu needs no
# dxil.dll). It is loaded at run time from the folder of the program or library that holds
# the GPU code (src/gpu/gpu_context.c), so it is copied there after each build and ships
# beside hem.exe, in the installer and in the SDK's bin/. Without it, wgpu picks the compiler
# itself (DXC on the search path, else FXC) and everything still works, only slower.

option(HEM_DXC "Windows: ship DXC so Direct3D 12 compiles shaders with it, not FXC" ON)
set(HEM_DXC_VERSION "v1.10.2611" CACHE STRING "DirectX Shader Compiler release")
set(HEM_DEPS_DIR "${CMAKE_BINARY_DIR}/_deps" CACHE PATH "Download cache for prebuilt deps")

if(WIN32 AND HEM_DXC)
  # The release archive (all architectures) and the libraries in it. Update with the version.
  set(_dxc_zip_name_v1.10.2611 dxc_2026_11_26.zip)
  set(_dxc_sha_v1.10.2611 c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113)
  set(_dxc_x64_sha_v1.10.2611 518cca724267f5d89e1ab5610b70cdcb29311ed65bb9f20ce956f451e7245238)
  set(_dxc_arm64_sha_v1.10.2611 679d7e3c1e47d52f7c15937e764f33bfeb10b871e4d42a188dc460ef57346d0b)
  set(_dxc_zip_name "${_dxc_zip_name_${HEM_DXC_VERSION}}")
  set(_dxc_sha "${_dxc_sha_${HEM_DXC_VERSION}}")
  if(NOT _dxc_sha)
    message(FATAL_ERROR "HEM_DXC_VERSION changed: add its archive and library hashes in Dxc.cmake")
  endif()
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|arm64|aarch64")
    set(_dxc_arch arm64)
  else()
    set(_dxc_arch x64)
  endif()
  set(_dxc_lib_sha "${_dxc_${_dxc_arch}_sha_${HEM_DXC_VERSION}}")

  set(_dxc_root "${HEM_DEPS_DIR}/dxc-${HEM_DXC_VERSION}")
  set(_dxc_zip "${HEM_DEPS_DIR}/${_dxc_zip_name}")
  set(_dxc_url "https://github.com/microsoft/DirectXShaderCompiler/releases/download/${HEM_DXC_VERSION}/${_dxc_zip_name}")
  if(NOT EXISTS "${_dxc_root}/.complete")
    message(STATUS "dxc: downloading ${_dxc_url}")
    file(DOWNLOAD "${_dxc_url}" "${_dxc_zip}" STATUS _st TLS_VERIFY ON EXPECTED_HASH SHA256=${_dxc_sha})
    list(GET _st 0 _code)
    if(NOT _code EQUAL 0)
      file(REMOVE "${_dxc_zip}")
      message(FATAL_ERROR "dxc download failed or hash mismatch: ${_st}")
    endif()
    file(REMOVE_RECURSE "${_dxc_root}")
    # the compiler library and the licence texts; the tools and other architectures stay out
    file(ARCHIVE_EXTRACT INPUT "${_dxc_zip}" DESTINATION "${_dxc_root}"
      PATTERNS "*dxcompiler.dll" "*LICEN*")
    file(REMOVE "${_dxc_zip}")
    file(TOUCH "${_dxc_root}/.complete")
  endif()

  file(GLOB_RECURSE _dxc_all "${_dxc_root}/*dxcompiler.dll")
  set(_dxc_lib "")
  foreach(_f IN LISTS _dxc_all)
    file(TO_CMAKE_PATH "${_f}" _fn)
    if(_fn MATCHES "/${_dxc_arch}/dxcompiler\\.dll$")
      set(_dxc_lib "${_f}")
    endif()
  endforeach()
  if(NOT _dxc_lib)
    message(FATAL_ERROR "dxc: no ${_dxc_arch} dxcompiler.dll under ${_dxc_root}: ${_dxc_all}")
  endif()
  file(SHA256 "${_dxc_lib}" _dxc_got)
  if(NOT _dxc_got STREQUAL _dxc_lib_sha)
    message(FATAL_ERROR "dxc: ${_dxc_lib} has SHA-256 ${_dxc_got}, expected ${_dxc_lib_sha}")
  endif()
  message(STATUS "dxc: ${HEM_DXC_VERSION} ${_dxc_arch} dxcompiler.dll (SHA-256 ${_dxc_got})")
  set(HEM_DXC_LIBRARY "${_dxc_lib}" CACHE INTERNAL "")
  file(GLOB _dxc_licences "${_dxc_root}/LICEN*")
  set(HEM_DXC_LICENCES "${_dxc_licences}" CACHE INTERNAL "")

  # Copy dxcompiler.dll into the output folder of each given target, once per folder, from a
  # single target that the GPU code's libraries depend on (so no two builds write the file at
  # the same time, and it is in place before any program runs).
  function(hem_dxc_beside)
    set(_cmds "")
    foreach(t IN LISTS ARGN)
      if(TARGET ${t})
        list(APPEND _cmds COMMAND ${CMAKE_COMMAND} -E copy_if_different "${HEM_DXC_LIBRARY}"
                                  "$<TARGET_FILE_DIR:${t}>/dxcompiler.dll")
      endif()
    endforeach()
    if(_cmds)
      add_custom_target(hem_dxc ALL ${_cmds} VERBATIM)
      foreach(t IN ITEMS hem_core hem_shared)
        if(TARGET ${t})
          add_dependencies(${t} hem_dxc)
        endif()
      endforeach()
    endif()
  endfunction()
endif()
