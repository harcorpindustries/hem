# AccessKit (https://accesskit.dev), the accessibility tree the app hands to the platform's
# screen-reader interface: NSAccessibility on macOS, UI Automation on Windows, AT-SPI on Linux.
# The pinned prebuilt C bindings (accesskit-c) are fetched like wgpu-native and checked
# against their SHA-256; no Rust toolchain is needed. Exposed as the imported static library
# target `hem_accesskit` (headers as <accesskit.h>, included as system headers so the
# project's warning flags do not apply to them).
#
# The shared library is used, not the static one: wgpu-native is a Rust static library too,
# and two Rust static libraries in one program define the same runtime symbols
# (rust_eh_personality). The shared library is copied next to the app after each build
# (hem_accesskit_copy) and ships with it: beside hem(.exe), in HEM.app/Contents/Frameworks,
# and in the AppImage.

option(HEM_ACCESSKIT "Desktop app: expose the interface to screen readers (AccessKit)" ON)
set(HEM_ACCESSKIT_VERSION "0.24.0" CACHE STRING "accesskit-c release")
set(HEM_DEPS_DIR "${CMAKE_BINARY_DIR}/_deps" CACHE PATH "Download cache for prebuilt deps")

if(HEM_ACCESSKIT AND HEM_BUILD_APP)
  # One archive holds every platform's libraries. Update the hash with the version.
  set(_ak_sha_0.24.0 648da01c966ad94aef91d15b3af3ffb1f988c137368608b441e3ca4e949cc186)
  set(_ak_sha "${_ak_sha_${HEM_ACCESSKIT_VERSION}}")
  if(NOT _ak_sha)
    message(FATAL_ERROR "HEM_ACCESSKIT_VERSION changed: add its archive hash in AccessKit.cmake")
  endif()
  set(_ak_root "${HEM_DEPS_DIR}/accesskit-c-${HEM_ACCESSKIT_VERSION}")
  set(_ak_zip "${HEM_DEPS_DIR}/accesskit-c-${HEM_ACCESSKIT_VERSION}.zip")
  set(_ak_url "https://github.com/AccessKit/accesskit-c/releases/download/${HEM_ACCESSKIT_VERSION}/accesskit-c-${HEM_ACCESSKIT_VERSION}.zip")
  if(NOT EXISTS "${_ak_root}/.complete")
    message(STATUS "accesskit-c: downloading ${_ak_url}")
    file(DOWNLOAD "${_ak_url}" "${_ak_zip}" STATUS _st TLS_VERIFY ON EXPECTED_HASH SHA256=${_ak_sha})
    list(GET _st 0 _code)
    if(NOT _code EQUAL 0)
      file(REMOVE "${_ak_zip}")
      message(FATAL_ERROR "accesskit-c download failed or hash mismatch: ${_st}")
    endif()
    file(REMOVE_RECURSE "${_ak_root}")
    file(ARCHIVE_EXTRACT INPUT "${_ak_zip}" DESTINATION "${_ak_root}")
    file(REMOVE "${_ak_zip}") # 70 MB of other platforms' libraries; the extract is kept
    file(TOUCH "${_ak_root}/.complete")
  endif()

  file(GLOB_RECURSE _ak_hdr "${_ak_root}/*/accesskit.h" "${_ak_root}/accesskit.h")
  list(GET _ak_hdr 0 _ak_hdr)
  get_filename_component(_ak_inc "${_ak_hdr}" DIRECTORY)
  get_filename_component(_ak_base "${_ak_inc}" DIRECTORY) # the folder with lib/ and include/

  if(APPLE)
    set(_ak_os macos)
    if(CMAKE_OSX_ARCHITECTURES)
      set(_ak_arch_src "${CMAKE_OSX_ARCHITECTURES}")
    else()
      set(_ak_arch_src "${CMAKE_SYSTEM_PROCESSOR}")
    endif()
  elseif(WIN32)
    set(_ak_os windows)
    set(_ak_arch_src "${CMAKE_SYSTEM_PROCESSOR}")
  else()
    set(_ak_os linux)
    set(_ak_arch_src "${CMAKE_SYSTEM_PROCESSOR}")
  endif()
  if(_ak_arch_src MATCHES "arm64|ARM64|aarch64")
    set(_ak_arch arm64)
  else()
    set(_ak_arch x86_64)
  endif()
  set(_ak_libdir "${_ak_base}/lib/${_ak_os}/${_ak_arch}")
  if(WIN32)
    string(APPEND _ak_libdir "/msvc")
  endif()
  set(_ak_shared "${_ak_libdir}/shared")
  if(WIN32)
    set(_ak_lib "${_ak_shared}/accesskit.dll")
    file(GLOB _ak_implib "${_ak_shared}/*.lib")
  elseif(APPLE)
    set(_ak_lib "${_ak_shared}/libaccesskit.dylib")
  else()
    set(_ak_lib "${_ak_shared}/libaccesskit.so")
  endif()
  if(NOT EXISTS "${_ak_lib}" OR (WIN32 AND NOT _ak_implib))
    file(GLOB_RECURSE _ak_all "${_ak_base}/lib/*")
    message(FATAL_ERROR "accesskit-c: no shared library at ${_ak_lib}; the archive has: ${_ak_all}")
  endif()
  message(STATUS "accesskit-c: ${HEM_ACCESSKIT_VERSION} ${_ak_os}/${_ak_arch}")
  message(STATUS "accesskit-c: library ${_ak_lib}")

  add_library(hem_accesskit SHARED IMPORTED GLOBAL)
  set_target_properties(hem_accesskit PROPERTIES
    IMPORTED_LOCATION "${_ak_lib}"
    INTERFACE_INCLUDE_DIRECTORIES "${_ak_inc}"
    INTERFACE_COMPILE_DEFINITIONS "HEM_HAVE_ACCESSKIT=1")
  set(_ak_id "")
  if(WIN32)
    list(GET _ak_implib 0 _ak_implib)
    set_property(TARGET hem_accesskit PROPERTY IMPORTED_IMPLIB "${_ak_implib}")
  elseif(APPLE)
    # the name the library gives itself, which the programs linking it record; when it is not
    # an @rpath name it is rewritten in them after the link (hem_accesskit_copy)
    execute_process(COMMAND otool -D "${_ak_lib}" OUTPUT_VARIABLE _ak_otool
                    OUTPUT_STRIP_TRAILING_WHITESPACE)
    string(REGEX REPLACE "^[^\n]*\n" "" _ak_id "${_ak_otool}")
    message(STATUS "accesskit-c: install name ${_ak_id}")
  else()
    # linked by name (-laccesskit), so programs look for libaccesskit.so by their rpath
    set_property(TARGET hem_accesskit PROPERTY IMPORTED_NO_SONAME TRUE)
  endif()
  set(HEM_ACCESSKIT_LIBRARY "${_ak_lib}" CACHE INTERNAL "")
  set(HEM_ACCESSKIT_ID "${_ak_id}" CACHE INTERNAL "")

  # Copy the library next to a target's executable after each build (it runs from there).
  function(hem_accesskit_copy target)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${HEM_ACCESSKIT_LIBRARY}"
              "$<TARGET_FILE_DIR:${target}>"
      VERBATIM)
    if(APPLE)
      set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH
        "@executable_path" "@executable_path/../Frameworks")
      if(HEM_ACCESSKIT_ID AND NOT HEM_ACCESSKIT_ID MATCHES "^@rpath/")
        add_custom_command(TARGET ${target} POST_BUILD
          COMMAND install_name_tool -change "${HEM_ACCESSKIT_ID}" "@rpath/libaccesskit.dylib"
                  "$<TARGET_FILE:${target}>"
          COMMAND codesign --force --sign - "$<TARGET_FILE:${target}>"
          VERBATIM)
      endif()
    elseif(UNIX)
      set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "$ORIGIN")
    endif()
  endfunction()
  # the licence texts ship with the app (THIRD_PARTY_NOTICES.md quotes them too)
  file(GLOB _ak_licences "${_ak_base}/LICENSE*")
  set(HEM_ACCESSKIT_LICENCES "${_ak_licences}" CACHE INTERNAL "")
endif()
