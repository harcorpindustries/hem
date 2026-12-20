# Fuzz targets (docs/testing.md, "Fuzzing"). Each is a libFuzzer entry point
# (LLVMFuzzerTestOneInput). With HEM_FUZZ (the ClusterFuzzLite build, .clusterfuzzlite/build.sh)
# they link the fuzzing engine named by HEM_FUZZ_ENGINE; otherwise fuzz_main.c replays the seed
# corpus and the regression inputs as a unit test (fuzz.<target>), so every crash found once
# stays fixed, under the sanitizers in the sanitize job.
#
#   corpus/<target>/        seed inputs (with any listed in hem_fuzzer's SEEDS)
#   regressions/<target>/   inputs that once crashed, named after what they found
#   <target>.dict           a libFuzzer dictionary (tokens of the format), when there is one

set(HEM_FUZZ_SRC ${CMAKE_CURRENT_SOURCE_DIR})
add_custom_target(hem_fuzzers) # every fuzz target (cmake --build ... --target hem_fuzzers)

# hem_fuzzer(<target> SOURCES src... [LIBS lib...] [SEEDS glob...])
function(hem_fuzzer target)
  cmake_parse_arguments(F "" "" "SOURCES;LIBS;SEEDS" ${ARGN})
  set(exe fuzz_${target})
  add_executable(${exe} ${F_SOURCES})
  target_include_directories(${exe} PRIVATE ${HEM_FUZZ_SRC} ${CMAKE_SOURCE_DIR}/src)
  target_link_libraries(${exe} PRIVATE hem_core ${F_LIBS})
  if(UNIX)
    target_link_libraries(${exe} PRIVATE m)
  endif()
  hem_set_warnings(${exe})
  add_dependencies(hem_fuzzers ${exe})
  if(HEM_FUZZ)
    separate_arguments(_engine UNIX_COMMAND "${HEM_FUZZ_ENGINE}")
    target_link_options(${exe} PRIVATE ${_engine})
    return()
  endif()
  target_sources(${exe} PRIVATE ${HEM_FUZZ_SRC}/fuzz_main.c)
  set(_globs ${F_SEEDS} ${HEM_FUZZ_SRC}/corpus/${target}/* ${HEM_FUZZ_SRC}/regressions/${target}/*)
  file(GLOB _inputs CONFIGURE_DEPENDS ${_globs})
  list(SORT _inputs)
  if(NOT _inputs)
    message(FATAL_ERROR "fuzz target ${target}: no seed or regression inputs")
  endif()
  add_test(NAME fuzz.${target} COMMAND ${exe} ${_inputs})
  set_tests_properties(fuzz.${target} PROPERTIES LABELS "unit" TIMEOUT 600)
endfunction()

hem_fuzzer(scene SOURCES fuzz_scene.c
           SEEDS ${CMAKE_SOURCE_DIR}/examples/*.json ${CMAKE_SOURCE_DIR}/examples/world/*.json)
hem_fuzzer(stl SOURCES fuzz_stl.c SEEDS ${CMAKE_SOURCE_DIR}/examples/meshes/*.stl)
hem_fuzzer(wav SOURCES fuzz_wav.c)
hem_fuzzer(parse_num SOURCES fuzz_parse_num.c)
hem_fuzzer(expr SOURCES fuzz_expr.c)
hem_fuzzer(checkpoint SOURCES fuzz_checkpoint.c)
hem_fuzzer(hemfile SOURCES fuzz_hemfile.c LIBS hem_zstd)
hem_fuzzer(mcp SOURCES fuzz_mcp.c LIBS hem_mcp hem_cjson)
