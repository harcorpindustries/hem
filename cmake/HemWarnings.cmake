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
endfunction()
