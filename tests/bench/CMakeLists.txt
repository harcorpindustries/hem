# GPU benchmark built against an installed SDK, so one source can time two builds:
#   cmake -S tests/bench -B build-bench -DCMAKE_PREFIX_PATH=<sdk prefix>
# Not part of the test suite; .github/workflows/bench.yml runs it.
cmake_minimum_required(VERSION 3.24)
project(hem_bench LANGUAGES C)

find_package(hem REQUIRED CONFIG)

add_executable(bench_gpu ${CMAKE_CURRENT_SOURCE_DIR}/bench_gpu.c)
target_link_libraries(bench_gpu PRIVATE hem::hem)
if(UNIX)
  target_link_libraries(bench_gpu PRIVATE m)
endif()
if(WIN32)
  add_custom_command(TARGET bench_gpu POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_RUNTIME_DLLS:bench_gpu> $<TARGET_FILE_DIR:bench_gpu>
    COMMAND_EXPAND_LISTS)
endif()
