# The benchmarks (bench_cpu, bench_gpu) built against an installed SDK, so one source can time
# two builds:  cmake -S tests/bench -B build-bench -DCMAKE_PREFIX_PATH=<sdk prefix>
# In the main build they are tests labelled "bench" (tests/CMakeLists.txt); the CI bench job
# (ci.yml) times bench_cpu and .github/workflows/bench.yml times bench_gpu against a base ref.
cmake_minimum_required(VERSION 3.24)
project(hem_bench LANGUAGES C)

find_package(hem REQUIRED CONFIG)

foreach(b bench_cpu bench_gpu)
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
