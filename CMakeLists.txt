cmake_minimum_required(VERSION 3.24)

project(hem VERSION 1.14.0 DESCRIPTION "GPU multiphysics world engine" LANGUAGES C)
# macOS: Objective-C for the Metal benchmark (tests/bench/bench_metal.m); enabled here because
# a language enabled only in a subdirectory is not set up everywhere CMake needs it
if(APPLE)
  enable_language(OBJC)
endif()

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
option(HEM_BUILD_SHARED "Build the shared library and SDK install rules" ON)
option(HEM_SANITIZE "Build with AddressSanitizer + UBSan (GCC/Clang)" OFF)
option(HEM_TSAN "Build with ThreadSanitizer (GCC/Clang; not with HEM_SANITIZE)" OFF)
option(HEM_ANALYZE "MSVC: run the code analyser (/analyze) on first-party code" OFF)
option(HEM_HARDEN "Build with hardening flags (stack protector, FORTIFY_SOURCE, CFG)" ON)
option(HEM_FUZZ "Link the fuzz targets (tests/fuzz) with a fuzzing engine (ClusterFuzzLite)" OFF)
# macOS: CPU FFTs through the Accelerate framework's vDSP (src/numerics/fft.c); off, or on
# other systems, they use the portable transform
option(HEM_ACCELERATE "macOS: use the Accelerate framework for CPU FFTs" ON)
set(HEM_FUZZ_ENGINE "-fsanitize=fuzzer" CACHE STRING "HEM_FUZZ: link flags of the fuzzing engine")
set(HEM_WINDOWS_ICON "" CACHE FILEPATH "Windows: .ico embedded into hem.exe (packaging)")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(HemWarnings)
include(HemVersion)
include(HemEmbed)
include(WgpuNative)
include(HemDeps)
include(AccessKit)
include(Dxc)

# ---------------------------------------------------------------- shaders
hem_embed_files(HEM_SHADER_HEADERS
  shaders/selftest.wgsl
  shaders/backdrop.wgsl
  shaders/fdtd.wgsl
  shaders/reduce.wgsl
  shaders/numerics/linalg.wgsl
  shaders/heat.wgsl
  shaders/heat_rays.wgsl
  shaders/acoustics.wgsl
  shaders/lbm.wgsl
  shaders/struct.wgsl
  shaders/particles.wgsl
  shaders/pic_mcc.wgsl
  shaders/pic_see.wgsl
  shaders/fluid_proj.wgsl
  shaders/fluid_comp.wgsl
  shaders/sdf.wgsl
  data/materials/library.json
)
# the material library's names as a constant table
set(HEM_LIBRARY_NAMES "${HEM_GENERATED_DIR}/embed/library_names.h")
add_custom_command(
  OUTPUT "${HEM_LIBRARY_NAMES}"
  COMMAND "${CMAKE_COMMAND}" -DIN=${CMAKE_SOURCE_DIR}/data/materials/library.json
          -DOUT=${HEM_LIBRARY_NAMES} -P "${CMAKE_SOURCE_DIR}/cmake/LibraryNames.cmake"
  DEPENDS "${CMAKE_SOURCE_DIR}/data/materials/library.json"
          "${CMAKE_SOURCE_DIR}/cmake/LibraryNames.cmake"
  COMMENT "Listing the material library"
  VERBATIM)
list(APPEND HEM_SHADER_HEADERS "${HEM_LIBRARY_NAMES}")
add_custom_target(hem_shaders DEPENDS ${HEM_SHADER_HEADERS})

# ---------------------------------------------------------------- core library
set(HEM_CORE_SOURCES
  src/core/log.c
  src/core/version.c
  src/api/solver.c
  src/gpu/gpu_context.c
  src/gpu/gpu_selftest.c
  src/gpu/readback.c
  src/gpu/gpu_tune.c
  src/platform/config_dir.c
  src/scene/scene.c
  src/scene/scene_json.c
  src/scene/scene_json_write.c
  src/scene/scene_world.c
  src/scene/scene_frames.c
  src/scene/scene_design.c
  src/scene/mesh.c
  src/scene/mesh_gate.c
  src/scene/checks.c
  src/fdtd/fdtd_setup.c
  src/fdtd/mat_pack.c
  src/fdtd/conformal.c
  src/fdtd/thin.c
  src/fdtd/fdtd_cpu.c
  src/fdtd/pic.c
  src/fdtd/pic_gpu.c
  src/fdtd/pic_see_gpu.c
  src/fdtd/gpu_reduce.c
  src/fdtd/fdtd_gpu.c
  src/fdtd/fdtd_tune.c
  src/fdtd/fdtd_multi.c
  src/fdtd/nf2ff.c
  src/fdtd/dft_decim.c
  src/fdtd/decomp.c
  src/fdtd/photons.c
  src/fdtd/sparams.c
  src/io/image_png.c
  src/io/slice_image.c
  src/io/out_csv.c
  src/io/out_vti.c
  src/io/si_units.c
  src/io/sha256.c
  src/io/hemfile.c
  src/io/run_state.c
  src/io/volume_map.c
  src/platform/thread.c
  src/platform/pool.c
  src/platform/activity.c
  src/io/scroll_input.c
  src/io/click_queue.c
  src/schema/options.c
  src/schema/sets_items.c
  src/schema/sets_world.c
  src/io/text_safe.c
  src/io/parse_num.c
  src/numerics/fft.c
  src/numerics/poisson.c
  src/numerics/gpu_num.c
  src/numerics/stencil.c
  src/numerics/krylov.c
  src/numerics/signal.c
  src/numerics/stencil_mg.c
  src/heat/heat_options.c
  src/heat/heat_setup.c
  src/heat/heat_cpu.c
  src/heat/heat_gpu.c
  src/heat/heat_module.c
  src/heat/heat_radiation.c
  src/heat/heat_ops.c
  src/acoustics/acoustics_options.c
  src/acoustics/acoustics_setup.c
  src/acoustics/acoustics_cpu.c
  src/acoustics/acoustics_gpu.c
  src/acoustics/acoustics_module.c
  src/fluid/fluid_options.c
  src/fluid/fluid_setup.c
  src/fluid/fluid_cpu.c
  src/fluid/fluid_proj.c
  src/fluid/fluid_proj_gpu.c
  src/fluid/fluid_comp.c
  src/fluid/fluid_comp_gpu.c
  src/fluid/fluid_gpu.c
  src/fluid/fluid_module.c
  src/fluid/fluid_ops.c
  src/struct/struct_options.c
  src/struct/struct_setup.c
  src/struct/struct_wave.c
  src/struct/struct_fe.c
  src/struct/struct_static.c
  src/struct/struct_modal.c
  src/struct/struct_gpu_fe.c
  src/struct/struct_gpu.c
  src/struct/struct_module.c
  src/struct/struct_ops.c
  src/rigid/rigid_options.c
  src/rigid/rigid_setup.c
  src/rigid/rigid_dyn.c
  src/rigid/rigid_module.c
  src/particles/particles_options.c
  src/particles/particles_ops.c
  src/particles/particles_core.c
  src/particles/particles_mpm.c
  src/particles/particles_sph.c
  src/particles/particles_dem.c
  src/particles/particles_gpu.c
  src/particles/particles_module.c
  src/pic/mcc.c
  src/pic/mcc_setup.c
  src/pic/mcc_argon.c
  src/pic/see.c
  src/pic/breakdown.c
  src/acoustics/acoustics_room.c
  src/acoustics/acoustics_ops.c
  src/thermo/if97.c
  src/thermo/thermo.c
  src/world/units.c
  src/world/transfer.c
  src/world/world.c
  src/world/checkpoint.c
  src/world/modules.c
  src/world/module_em.c
  src/world/module_particles.c
  src/world/frames.c
  src/world/quantities.c
  src/world/advisor.c
  src/world/budget.c
  src/world/validity.c
  src/doc/capability.c
  src/doc/doc.c
  src/doc/graph.c
  src/cad/expr.c
  src/doc/entity.c
  src/doc/feature.c
  src/doc/history.c
  src/doc/tools.c
  src/doc/ops.c
  src/cad/snap.c
  src/cad/predicates.c
  src/cad/sdf.c
  src/cad/nurbs.c
  src/cad/curve2d.c
  src/cad/sdf_gpu.c
  src/cad/sketch.c
  src/cad/solver.c
  src/cad/design.c
  src/cad/design_options.c
  src/cad/sketch_ops.c
  src/cad/sketch_edit.c
  src/project/project.c
  src/project/project_options.c
  src/project/run.c
  src/project/recorder.c
  src/project/recording.c
  src/project/meshes.c
)

# the CPU solver runs its loops on a thread pool
find_package(Threads REQUIRED)

# the exact predicates' error bounds and two-product assume no fused multiply-add
if(NOT MSVC)
  set_source_files_properties(src/cad/predicates.c PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()

# static archive used by the app, the CLI and the tests
add_library(hem_core STATIC ${HEM_CORE_SOURCES})
add_dependencies(hem_core hem_shaders)
target_include_directories(hem_core
  PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include ${HEM_GENERATED_DIR}
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(hem_core SYSTEM PRIVATE ${HEM_STB_DIR})
target_compile_definitions(hem_core PUBLIC HEM_STATIC)
target_link_libraries(hem_core PUBLIC wgpu_native Threads::Threads PRIVATE hem_cjson hem_zstd)
if(UNIX)
  target_link_libraries(hem_core PUBLIC m)
endif()
if(APPLE AND HEM_ACCELERATE)
  target_compile_definitions(hem_core PRIVATE HEM_HAVE_ACCELERATE)
  target_link_libraries(hem_core PUBLIC "-framework Accelerate")
endif()
hem_set_warnings(hem_core)

# ---------------------------------------------------------------- shared library (SDK)
if(HEM_BUILD_SHARED)
  include(HemSdk)
endif()

# ---------------------------------------------------------------- cli
# the CLI is a client of the public API only (no access to src/)
# Windows: version resource (company, product, copyright) in each executable
# and the command line read as UTF-16 and converted to UTF-8 (src/platform/cmdline_utf8.c),
# with a manifest that makes UTF-8 the process code page, so paths with any characters open
function(hem_version_resource target name description)
  target_sources(${target} PRIVATE ${CMAKE_SOURCE_DIR}/src/platform/cmdline_utf8.c)
  if(WIN32)
    set(HEM_RC_NAME "${name}")
    set(HEM_RC_DESCRIPTION "${description}")
    configure_file(${CMAKE_SOURCE_DIR}/packaging/windows/version.rc.in
                   ${CMAKE_BINARY_DIR}/${name}_version.rc @ONLY)
    target_sources(${target} PRIVATE ${CMAKE_BINARY_DIR}/${name}_version.rc)
    if(MSVC)
      target_sources(${target} PRIVATE ${CMAKE_SOURCE_DIR}/packaging/windows/utf8.manifest)
    endif()
    target_link_libraries(${target} PRIVATE shell32)
  endif()
endfunction()

# ---------------------------------------------------------------- V&V report
# the metrics (FSV, GCI), the report writer and the case registry (src/validation), with the
# cases under tests/validation/cases; used by hem-cli validate, the MCP tools and the app
# (docs/validation.md)
add_library(hem_validation STATIC
  src/validation/vv_metrics.c
  src/validation/vv_registry.c
  src/validation/vv_report.c
  tests/validation/cases/vv_thermo.c
  tests/validation/cases/vv_acoustics.c
  tests/validation/cases/vv_heat.c
  tests/validation/cases/vv_fluid.c
  tests/validation/cases/vv_em.c
  tests/validation/cases/vv_em_scatter.c
)
target_include_directories(hem_validation
  PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/src
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/validation)
target_link_libraries(hem_validation PUBLIC hem_core PRIVATE hem_cjson)
hem_set_warnings(hem_validation)

add_executable(hem-cli src/cli/main_cli.c src/cli/cli_validate.c)
hem_version_resource(hem-cli hem-cli "HEM command-line runner")
target_include_directories(hem-cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(hem-cli PRIVATE hem_core hem_validation hem_cjson)
hem_set_warnings(hem-cli)

# ---------------------------------------------------------------- MCP server
# hem_mcp: the protocol, tools and transports (shared by hem-mcp and the app's agent link)
hem_embed_files(HEM_MCP_EMBEDS docs/scene-format.md docs/mcp.md)
add_custom_target(hem_mcp_embeds DEPENDS ${HEM_MCP_EMBEDS})
add_library(hem_mcp STATIC
  src/mcp/server.c
  src/mcp/util.c
  src/mcp/tools_scene.c
  src/mcp/tools_options.c
  src/mcp/tools_run.c
  src/mcp/tools_results.c
  src/mcp/tools_app.c
  src/mcp/tools_particles.c
  src/mcp/tools_world.c
  src/mcp/tools_couplings.c
  src/mcp/tools_validity.c
  src/mcp/tools_project.c
  src/mcp/tools_acoustics.c
  src/mcp/tools_fluid.c
  src/mcp/tools_struct.c
  src/mcp/tools_rigid.c
  src/mcp/tools_lagrangian.c
  src/mcp/limits.c
  src/mcp/tools_doc.c
  src/mcp/tools_design.c
  src/mcp/tools_validation.c
  src/mcp/resources.c
  src/mcp/prompts.c
  src/mcp/http.c
  src/mcp/token.c
)
add_dependencies(hem_mcp hem_mcp_embeds)
target_include_directories(hem_mcp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(hem_mcp PUBLIC hem_core hem_validation hem_cjson Threads::Threads)
if(WIN32)
  target_link_libraries(hem_mcp PUBLIC ws2_32)
endif()
hem_set_warnings(hem_mcp)

add_executable(hem-mcp src/mcp/main_mcp.c src/platform/paths.c)
hem_version_resource(hem-mcp hem-mcp "HEM MCP server")
target_compile_definitions(hem-mcp PRIVATE
  HEM_SOURCE_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/examples")
target_link_libraries(hem-mcp PRIVATE hem_mcp)
hem_set_warnings(hem-mcp)

# ---------------------------------------------------------------- app
if(HEM_BUILD_APP)
  hem_embed_files(HEM_APP_EMBEDS
    shaders/ui.wgsl
    shaders/glass.wgsl
    shaders/slice.wgsl
    shaders/slice_quad.wgsl
    shaders/record.wgsl
    shaders/view3d.wgsl
    shaders/volume.wgsl
    examples/demo_tactical.json
    "${HEM_FONT_FILE}"
    "${HEM_INTER_DIR}/Inter-Regular.ttf"
    "${HEM_INTER_DIR}/Inter-Medium.ttf"
    assets/brand/harcorp_wordmark.png
  )
  add_custom_target(hem_app_embeds DEPENDS ${HEM_APP_EMBEDS})

  add_executable(hem
    src/app/main_app.c
    src/app/a11y.c
    src/app/a11y_ak.c
    src/app/a11y_json.c
    src/app/a11y_tree.c
    src/app/a11y_ui.c
    src/app/agent.c
    src/app/agent_ui.c
    src/app/backdrop.c
    src/app/brand.c
    src/app/brand_fit.c
    src/app/capabilities.c
    src/app/tools_tab.c
    src/app/layouts.c
    src/app/workspaces.c
    src/app/capabilities_page.c
    src/app/commands.c
    src/app/edit.c
    src/app/frame_prof.c
    src/app/glass.c
    src/app/glass_region.c
    src/app/glass_tint.c
    src/app/history.c
    src/app/inspect.c
    src/app/design_ui.c
    src/app/sketch_view.c
    src/app/sketch_ui.c
    src/app/live_resize.c
    src/app/logbuf.c
    src/app/menu.c
    src/app/panels.c
    src/app/sheets.c
    src/app/windows.c
    src/app/results.c
    src/app/particles_view.c
    src/app/photons_view.c
    src/app/sound_view.c
    src/app/flow_view.c
    src/app/struct_model.c
    src/app/struct_view.c
    src/app/couplings_ui.c
    src/app/world_run.c
    src/app/project_state.c
    src/app/recovery.c
    src/app/prefs.c
    src/app/sim.c
    src/app/sim_speed.c
    src/app/slice.c
    src/app/start.c
    src/app/timeline.c
    src/app/timeline_marks.c
    src/app/cam3d.c
    src/app/plot_cols.c
    src/app/view3d.c
    src/app/volume.c
    src/app/welcome_bg.c
    src/app/tour.c
    src/app/ui_drawdata.c
    src/app/ui_render.c
    src/app/ui_scale.c
    src/app/ui_theme.c
    src/app/ui_widgets.c
    src/app/validation_sheet.c
    src/platform/file_dialog.c
    src/platform/gestures.c
    src/platform/os_prefs.c
    src/platform/modal_tick.c
    src/platform/open_docs.c
    src/platform/paths.c
    src/platform/surface_glfw.c
  )
  # development builds find the examples in the source tree when none sit next to the app
  target_compile_definitions(hem PRIVATE
    HEM_SOURCE_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/examples")
  add_dependencies(hem hem_app_embeds)

  # Nuklear implementation: third-party code, built without the project's warning flags
  add_library(hem_nuklear STATIC src/app/nk_impl.c)
  target_include_directories(hem_nuklear PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_include_directories(hem_nuklear SYSTEM PUBLIC ${HEM_NUKLEAR_DIR})
  target_include_directories(hem PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_include_directories(hem SYSTEM PRIVATE ${HEM_NUKLEAR_DIR} ${HEM_STB_DIR})
  target_link_libraries(hem PRIVATE hem_core hem_mcp hem_validation hem_nuklear glfw)
  # screen readers (cmake/AccessKit.cmake): the platform's adapter, or none
  if(TARGET hem_accesskit)
    target_link_libraries(hem PRIVATE hem_accesskit)
    hem_accesskit_copy(hem)
  endif()
  if(TARGET hem_accesskit AND APPLE)
    target_sources(hem PRIVATE src/app/a11y_adapter_macos.c)
  elseif(TARGET hem_accesskit AND WIN32)
    target_sources(hem PRIVATE src/app/a11y_adapter_windows.c)
  elseif(TARGET hem_accesskit AND UNIX)
    target_sources(hem PRIVATE src/app/a11y_adapter_linux.c)
  else()
    target_sources(hem PRIVATE src/app/a11y_adapter_none.c)
  endif()
  if(UNIX)
    target_link_libraries(hem PRIVATE m)
  endif()
  if(WIN32)
    hem_version_resource(hem hem "HEM electromagnetic simulator")
    target_link_libraries(hem PRIVATE comdlg32)
    # GUI subsystem (no console window from the Start menu), keeping main() as entry point
    set_target_properties(hem PROPERTIES WIN32_EXECUTABLE ON)
    if(MSVC)
      target_link_options(hem PRIVATE /ENTRY:mainCRTStartup)
    endif()
    if(HEM_WINDOWS_ICON)
      file(TO_CMAKE_PATH "${HEM_WINDOWS_ICON}" _hem_ico)
      file(WRITE ${CMAKE_BINARY_DIR}/hem_icon.rc "1 ICON \"${_hem_ico}\"\n")
      target_sources(hem PRIVATE ${CMAKE_BINARY_DIR}/hem_icon.rc)
    endif()
  endif()
  if(WIN32)
    # the system's display settings (src/platform/os_prefs.c): registry and SystemParametersInfo
    target_link_libraries(hem PRIVATE advapi32 user32)
    # files opened from Explorer handed to the HEM that runs (src/platform/open_docs_win32.c)
    target_sources(hem PRIVATE src/platform/open_docs_win32.c)
  endif()
  if(APPLE)
    # the menus in the system menu bar (Objective-C runtime from C)
    target_sources(hem PRIVATE src/platform/menubar_macos.c)
    # files opened from Finder and the Dock (src/platform/open_docs_macos.c)
    target_sources(hem PRIVATE src/platform/open_docs_macos.c)
    target_link_libraries(hem PRIVATE "-framework Cocoa" "-framework QuartzCore" "-framework Metal" objc)
  endif()
  hem_set_warnings(hem)
endif()

# ---------------------------------------------------------------- tests
if(HEM_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
elseif(HEM_FUZZ)
  # the ClusterFuzzLite build (.clusterfuzzlite/build.sh): the fuzz targets alone
  add_subdirectory(tests/fuzz)
endif()

# ---------------------------------------------------------------- DXC (Windows)
# dxcompiler.dll beside every program that may open a Direct3D 12 device (cmake/Dxc.cmake): one
# folder holds the CLI, the MCP server and the app, one the tests and benchmarks, one the SDK
# library
if(COMMAND hem_dxc_beside)
  hem_dxc_beside(hem-cli hem_shared test_core)
endif()
