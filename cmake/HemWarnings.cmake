# Compiler warnings / sanitizers applied to first-party targets only.
function(hem_set_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /utf-8 /external:W0)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    if(HEM_WERROR)
      target_compile_options(${target} PRIVATE /WX)
    endif()
    if(HEM_ANALYZE)
      # /analyze:external- keeps third-party headers out of the report
      target_compile_options(${target} PRIVATE /analyze /analyze:external-)
    endif()
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wshadow -Wstrict-prototypes
                                             -Wno-unused-parameter)
    if(HEM_WERROR)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
    if(HEM_SANITIZE)
      # every UBSan finding aborts the test, whatever UBSAN_OPTIONS says
      # float-cast-overflow: a float to int conversion out of range (NaN, inf) is undefined;
      # GCC leaves this check out of -fsanitize=undefined, so it is named explicitly
      target_compile_options(${target} PRIVATE -fsanitize=address,undefined,float-cast-overflow
                                               -fno-sanitize-recover=all -fno-omit-frame-pointer)
      target_link_options(${target} PRIVATE -fsanitize=address,undefined,float-cast-overflow)
    endif()
    if(HEM_TSAN)
      target_compile_options(${target} PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
      target_link_options(${target} PRIVATE -fsanitize=thread)
    endif()
  endif()
  hem_set_hardening(${target})
  hem_set_optimization(${target})
endfunction()

# Hardening flags from the OpenSSF Compiler Options Hardening Guide for C and C++: stack
# protection, fortified libc calls in optimised builds, control-flow protection, and a
# read-only relocation table with no executable stack on Linux. Sanitizer builds skip it
# (the sanitizers instrument the same calls). HEM_HARDEN=OFF turns it off.
function(hem_set_hardening target)
  if(NOT HEM_HARDEN OR HEM_SANITIZE OR HEM_TSAN)
    return()
  endif()
  get_target_property(_type ${target} TYPE)
  if(MSVC)
    target_compile_options(${target} PRIVATE /guard:cf)
    if(NOT _type STREQUAL "STATIC_LIBRARY")
      target_link_options(${target} PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
    endif()
    return()
  endif()
  target_compile_options(${target} PRIVATE -fstack-protector-strong
    $<$<NOT:$<CONFIG:Debug>>:-U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3>)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_options(${target} PRIVATE -fstack-clash-protection)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
      target_compile_options(${target} PRIVATE -fcf-protection=full)
    endif()
    if(NOT _type STREQUAL "STATIC_LIBRARY")
      target_link_options(${target} PRIVATE -Wl,-z,relro -Wl,-z,now -Wl,-z,noexecstack)
    endif()
  endif()
endfunction()
