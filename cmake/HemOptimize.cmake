# Optimisation of first-party code (PLAN.md Phase 12f item 10). None of it changes results: the
# C standard mode keeps floating-point contraction as it was (-std=c11, no -ffast-math), and the
# tests compare the same digests and tolerances with and without it.
#
#   HEM_CPU_TUNE  ON: on arm64 macOS, code for the Apple M1 (-mcpu=apple-m1), the baseline every
#                 Apple silicon Mac runs; nothing on any other target (universal builds keep the
#                 generic arm64 slice)
#   HEM_LTO       ON: link-time optimisation (CMake's INTERPROCEDURAL_OPTIMIZATION) in Release
#                 and RelWithDebInfo builds, where the compiler supports it; off with the
#                 sanitizers and fuzzing
#   HEM_PGO       OFF | GENERATE | USE: profile-guided optimisation with Clang or GCC.
#                 GENERATE instruments the build; running tools/pgo_train.py on it writes the
#                 profile from the reference workloads; USE builds with HEM_PGO_PROFILE (Clang:
#                 the merged .profdata file; GCC: the directory of .gcda files)
option(HEM_CPU_TUNE "arm64 macOS: tune the code for Apple silicon (-mcpu=apple-m1)" ON)
option(HEM_LTO "Link-time optimisation in Release and RelWithDebInfo builds" ON)
set(HEM_PGO "OFF" CACHE STRING "Profile-guided optimisation: OFF, GENERATE or USE")
set_property(CACHE HEM_PGO PROPERTY STRINGS OFF GENERATE USE)
set(HEM_PGO_PROFILE "${CMAKE_BINARY_DIR}/pgo/hem.profdata" CACHE PATH
    "HEM_PGO=USE: the profile (Clang: merged .profdata; GCC: directory of .gcda files)")
set(HEM_PGO_DIR "${CMAKE_BINARY_DIR}/pgo" CACHE PATH
    "HEM_PGO=GENERATE: where the instrumented programs write their raw profiles")

# -mcpu=apple-m1 when every slice of this build is arm64 macOS
set(_hem_cpu_flags "")
if(HEM_CPU_TUNE AND APPLE AND CMAKE_C_COMPILER_ID MATCHES "Clang")
  if(CMAKE_OSX_ARCHITECTURES)
    set(_hem_archs "${CMAKE_OSX_ARCHITECTURES}")
  else()
    set(_hem_archs "${CMAKE_SYSTEM_PROCESSOR}")
  endif()
  if(_hem_archs STREQUAL "arm64")
    include(CheckCCompilerFlag)
    check_c_compiler_flag(-mcpu=apple-m1 HEM_HAVE_MCPU_APPLE_M1)
    if(HEM_HAVE_MCPU_APPLE_M1)
      set(_hem_cpu_flags -mcpu=apple-m1)
    endif()
  endif()
endif()

# link-time optimisation
set(_hem_lto OFF)
if(HEM_LTO AND NOT HEM_SANITIZE AND NOT HEM_TSAN AND NOT HEM_FUZZ)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT _hem_ipo_ok OUTPUT _hem_ipo_msg LANGUAGES C)
  if(_hem_ipo_ok)
    set(_hem_lto ON)
  else()
    message(STATUS "HEM_LTO: link-time optimisation not supported here: ${_hem_ipo_msg}")
  endif()
endif()

# profile-guided optimisation
set(_hem_pgo_compile "")
set(_hem_pgo_link "")
string(TOUPPER "${HEM_PGO}" _hem_pgo)
if(_hem_pgo STREQUAL "GENERATE" OR _hem_pgo STREQUAL "USE")
  if(CMAKE_C_COMPILER_ID MATCHES "Clang")
    if(_hem_pgo STREQUAL "GENERATE")
      set(_hem_pgo_compile "-fprofile-instr-generate=${HEM_PGO_DIR}/hem-%p-%m.profraw")
      set(_hem_pgo_link "${_hem_pgo_compile}")
    else()
      if(NOT EXISTS "${HEM_PGO_PROFILE}")
        message(FATAL_ERROR "HEM_PGO=USE: no profile at ${HEM_PGO_PROFILE} (tools/pgo_train.py)")
      endif()
      set(_hem_pgo_compile "-fprofile-instr-use=${HEM_PGO_PROFILE}" -Wno-profile-instr-unprofiled
          -Wno-profile-instr-out-of-date)
    endif()
  elseif(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    if(_hem_pgo STREQUAL "GENERATE")
      set(_hem_pgo_compile "-fprofile-generate=${HEM_PGO_DIR}" -fprofile-update=atomic)
      set(_hem_pgo_link "-fprofile-generate=${HEM_PGO_DIR}")
    else()
      set(_hem_pgo_compile "-fprofile-use=${HEM_PGO_PROFILE}" -fprofile-partial-training
          -Wno-missing-profile)
    endif()
  else()
    message(FATAL_ERROR "HEM_PGO: supported with Clang and GCC only")
  endif()
elseif(NOT _hem_pgo STREQUAL "OFF")
  message(FATAL_ERROR "HEM_PGO must be OFF, GENERATE or USE (not '${HEM_PGO}')")
endif()

# every program that links instrumented code needs the profile runtime
if(_hem_pgo_link)
  add_link_options(${_hem_pgo_link})
endif()

message(STATUS "HEM optimisation: cpu tune '${_hem_cpu_flags}', LTO ${_hem_lto}, PGO ${_hem_pgo}")

# Apply to a first-party target (called from hem_set_warnings).
function(hem_set_optimization target)
  if(_hem_cpu_flags)
    target_compile_options(${target} PRIVATE ${_hem_cpu_flags})
  endif()
  if(_hem_lto)
    set_target_properties(${target} PROPERTIES
      INTERPROCEDURAL_OPTIMIZATION_RELEASE ON
      INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
  endif()
  if(_hem_pgo_compile)
    target_compile_options(${target} PRIVATE ${_hem_pgo_compile})
  endif()
endfunction()
