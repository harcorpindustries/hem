# The benchmarks (bench_cpu, bench_gpu, bench_workloads) built against an installed SDK, so one source can time
# two builds:  cmake -S tests/bench -B build-bench -DCMAKE_PREFIX_PATH=<sdk prefix>
# In the main build they are tests labelled "bench" (tests/CMakeLists.txt); the CI bench job
# (ci.yml) times bench_cpu and .github/workflows/bench.yml times bench_gpu and bench_workloads
# against a base ref. bench_workloads reads its scenes from the source tree: give it --root.
cmake_minimum_required(VERSION 3.24)
project(hem_bench LANGUAGES C)

find_package(hem REQUIRED CONFIG)

foreach(b bench_cpu bench_gpu bench_workloads)
  add_executable(${b} ${CMAKE_CURRENT_SOURCE_DIR}/${b}.c)
  target_link_libraries(${b} PRIVATE hem::hem)
  if(UNIX)
    target_link_libraries(${b} PRIVATE m)
  endif()
  if(WIN32)
    add_custom_command(TARGET ${b} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_RUNTIME_DLLS:${b}> $<TARGET_FILE_DIR:${b}>
      COMMAND_EXPAND_LISTS)
  endif()
endforeach()
