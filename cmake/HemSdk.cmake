# Shared library `hem` (CMake target hem::hem) with only the public API exported, plus the
# install rules and CMake package that make up the SDK:
#   include/hem/*.h, lib/ (or bin/ on Windows), lib/cmake/hem/
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

add_library(hem_shared SHARED ${HEM_CORE_SOURCES})
add_library(hem::hem ALIAS hem_shared)
add_dependencies(hem_shared hem_shaders)
target_include_directories(hem_shared
  PUBLIC  $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/include>
          $<BUILD_INTERFACE:${HEM_GENERATED_DIR}>
          $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
  PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_include_directories(hem_shared SYSTEM PRIVATE ${HEM_STB_DIR})
target_compile_definitions(hem_shared PRIVATE HEM_BUILDING_SHARED)
target_link_libraries(hem_shared PRIVATE wgpu_native hem_cjson hem_zstd Threads::Threads)
if(UNIX)
  target_link_libraries(hem_shared PRIVATE m)
endif()
hem_set_warnings(hem_shared)

# Separate output directory: on Windows hem.dll / hem.lib would otherwise sit next to hem.exe.
set_target_properties(hem_shared PROPERTIES
  OUTPUT_NAME hem
  EXPORT_NAME hem
  VERSION ${PROJECT_VERSION}
  SOVERSION ${PROJECT_VERSION_MAJOR}
  C_VISIBILITY_PRESET hidden
  MACOSX_RPATH ON
  INSTALL_NAME_DIR "@rpath"
  ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/sdk
  LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/sdk
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/sdk)

# Export only hem_* (the statically linked wgpu-native would otherwise leak its symbols;
# internal hem_* functions are hidden by the visibility preset).
if(APPLE)
  target_link_options(hem_shared PRIVATE "LINKER:-exported_symbol,_hem_*")
elseif(UNIX)
  set(_vs ${CMAKE_BINARY_DIR}/hem_exports.map)
  file(WRITE ${_vs} "{\n  global: hem_*;\n  local: *;\n};\n")
  target_link_options(hem_shared PRIVATE "LINKER:--version-script=${_vs}")
  set_property(TARGET hem_shared APPEND PROPERTY LINK_DEPENDS ${_vs})
endif()

install(TARGETS hem_shared EXPORT hemTargets
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES
  ${CMAKE_SOURCE_DIR}/include/hem/hem.h
  ${CMAKE_SOURCE_DIR}/include/hem/scene.h
  ${CMAKE_SOURCE_DIR}/include/hem/solver.h
  ${CMAKE_SOURCE_DIR}/include/hem/export.h
  ${CMAKE_SOURCE_DIR}/include/hem/world.h
  ${HEM_GENERATED_DIR}/hem/version.h
  DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/hem)
install(FILES ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md
  DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/hem)
# Windows: DXC beside hem.dll, where the library looks for it (cmake/Dxc.cmake)
if(HEM_DXC_LIBRARY)
  install(FILES ${HEM_DXC_LIBRARY} DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
install(EXPORT hemTargets NAMESPACE hem:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/hem)

configure_package_config_file(${CMAKE_SOURCE_DIR}/cmake/hemConfig.cmake.in
  ${CMAKE_BINARY_DIR}/hemConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/hem)
write_basic_package_version_file(${CMAKE_BINARY_DIR}/hemConfigVersion.cmake
  VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(FILES ${CMAKE_BINARY_DIR}/hemConfig.cmake ${CMAKE_BINARY_DIR}/hemConfigVersion.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/hem)
