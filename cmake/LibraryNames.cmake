# Script mode: cmake -DIN=<library.json> -DOUT=<header> -P LibraryNames.cmake
# The material library's names as a constant C array, so the program needs no table filled at
# run time to hand out names that live as long as it does.
file(READ "${IN}" _json)
string(JSON _n LENGTH "${_json}" materials)
set(_body "")
if(_n GREATER 0)
  math(EXPR _last "${_n} - 1")
  foreach(_i RANGE ${_last})
    string(JSON _name GET "${_json}" materials ${_i} name)
    if(NOT _name MATCHES "^[A-Za-z0-9_-]+$")
      message(FATAL_ERROR "material library: name '${_name}' is not letters, digits, _ or -")
    endif()
    string(APPEND _body "    \"${_name}\",\n")
  endforeach()
endif()
file(WRITE "${OUT}.tmp"
  "/* generated from ${IN} - do not edit */\n"
  "#pragma once\n"
  "static const char *const hem_library_names[] = {\n${_body}    0};\n"
  "#define hem_library_name_count ${_n}\n")
file(COPY_FILE "${OUT}.tmp" "${OUT}" ONLY_IF_DIFFERENT)
file(REMOVE "${OUT}.tmp")
