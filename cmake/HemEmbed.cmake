# Embed text files (WGSL shaders, fonts) as C byte arrays in generated headers.
#   hem_embed_files(<out_var> file1 file2 ...)
# shaders/foo.wgsl -> ${HEM_GENERATED_DIR}/embed/foo_wgsl.h with
#   static const char hem_embed_foo_wgsl[] = {..., 0};
function(hem_embed_files out_var)
  set(_outs "")
  foreach(_rel IN LISTS ARGN)
    get_filename_component(_name "${_rel}" NAME)
    string(MAKE_C_IDENTIFIER "${_name}" _id)
    if(IS_ABSOLUTE "${_rel}")
      set(_in "${_rel}")
    else()
      set(_in "${CMAKE_SOURCE_DIR}/${_rel}")
    endif()
    set(_out "${HEM_GENERATED_DIR}/embed/${_id}.h")
    add_custom_command(
      OUTPUT "${_out}"
      COMMAND "${CMAKE_COMMAND}" -DIN=${_in} -DOUT=${_out} -DID=hem_embed_${_id}
              -P "${CMAKE_SOURCE_DIR}/cmake/EmbedFile.cmake"
      DEPENDS "${_in}" "${CMAKE_SOURCE_DIR}/cmake/EmbedFile.cmake"
      COMMENT "Embedding ${_rel}"
      VERBATIM)
    list(APPEND _outs "${_out}")
  endforeach()
  set(${out_var} ${_outs} PARENT_SCOPE)
endfunction()
