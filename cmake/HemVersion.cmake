# Single version source: project(VERSION) -> generated hem/version.h
set(HEM_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")

set(HEM_GIT_SHA "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" rev-parse --short=10 HEAD
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE _sha OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET
    RESULT_VARIABLE _res)
  if(_res EQUAL 0 AND _sha)
    set(HEM_GIT_SHA "${_sha}")
  endif()
endif()

configure_file("${CMAKE_SOURCE_DIR}/include/hem/version.h.in"
               "${HEM_GENERATED_DIR}/hem/version.h" @ONLY)
