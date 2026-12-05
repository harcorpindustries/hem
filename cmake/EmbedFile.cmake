# Script mode: cmake -DIN=<file> -DOUT=<header> -DID=<identifier> -P EmbedFile.cmake
file(READ "${IN}" _hex HEX)
string(LENGTH "${_hex}" _len)
math(EXPR _bytes "${_len} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _arr "${_hex}")
string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],){16})" "\\1\n    " _arr "${_arr}")
file(WRITE "${OUT}.tmp"
  "/* generated from ${IN} - do not edit */\n"
  "#pragma once\n"
  "static const char ${ID}[] = {\n    ${_arr}0x00\n};\n"
  "#define ${ID}_size ((unsigned long)${_bytes})\n")
file(COPY_FILE "${OUT}.tmp" "${OUT}" ONLY_IF_DIFFERENT)
file(REMOVE "${OUT}.tmp")
