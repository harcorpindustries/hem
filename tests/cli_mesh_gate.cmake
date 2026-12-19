# unit.cli_mesh_gate: hem-cli refuses mesh files a scene or project names outside its own
# folder (docs/scene-format.md, "Security"), naming each one, and loads them with
# --allow-outside-meshes, for that command only.
# -DCLI=<hem-cli> -DMESH=<an STL file> -DOUT=<folder>
file(REMOVE_RECURSE "${OUT}")
set(ENV{HEM_MESH_CACHE} "${OUT}/cache") # embedded meshes' copies: this test's own
file(MAKE_DIRECTORY "${OUT}/doc/meshes" "${OUT}/elsewhere")
file(COPY_FILE "${MESH}" "${OUT}/doc/meshes/part.stl")
file(COPY_FILE "${MESH}" "${OUT}/elsewhere/secret.stl")

set(HEAD "{\"schema_version\":1,\"name\":\"gate\",\"domain\":{\"min\":[-0.1,-0.1,-0.1],\"max\":[0.1,0.1,0.1],\"cell\":0.01},\"time\":{\"steps\":4},\"objects\":[")
set(TAIL "]}")
function(mesh_obj var name file)
  set(${var} "{\"name\":\"${name}\",\"type\":\"mesh\",\"material\":\"pec\",\"file\":\"${file}\",\"scale\":0.001}" PARENT_SCOPE)
endfunction()
mesh_obj(IN in "meshes/part.stl")
mesh_obj(UP up "../elsewhere/secret.stl")
mesh_obj(ABS abs "${OUT}/elsewhere/secret.stl")
file(WRITE "${OUT}/doc/inside.json" "${HEAD}${IN}${TAIL}")
file(WRITE "${OUT}/doc/up.json" "${HEAD}${IN},${UP}${TAIL}")
file(WRITE "${OUT}/doc/abs.json" "${HEAD}${ABS}${TAIL}")

function(run_ok)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "failed (${rc}): ${ARGN}\n${out}\n${err}")
  endif()
  set(LAST "${out}${err}" PARENT_SCOPE)
endfunction()
function(run_refused)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(rc EQUAL 0)
    message(FATAL_ERROR "not refused: ${ARGN}\n${out}\n${err}")
  endif()
  # the message names the file by its resolved path, and the opt-in
  if(NOT "${out}${err}" MATCHES "outside its folder" OR
     NOT "${out}${err}" MATCHES "secret\\.stl" OR
     NOT "${out}${err}" MATCHES "--allow-outside-meshes")
    message(FATAL_ERROR "refused without naming the file and the opt-in: ${ARGN}\n${out}\n${err}")
  endif()
endfunction()

# inside its folder: as before
run_ok("${CLI}" project save "${OUT}/doc/inside.json" -o "${OUT}/inside.hem")
run_ok("${CLI}" run "${OUT}/inside.hem" --cpu --steps 2 -o "${OUT}/p.csv")

# "..", and an absolute path: refused by every command that opens a document
foreach(doc up abs)
  run_refused("${CLI}" project save "${OUT}/doc/${doc}.json" -o "${OUT}/${doc}.hem")
  run_refused("${CLI}" run "${OUT}/doc/${doc}.json" --cpu --steps 2 -o "${OUT}/p.csv")
  run_refused("${CLI}" sparams "${OUT}/doc/${doc}.json" --cpu --out-dir "${OUT}")
  run_refused("${CLI}" world "${OUT}/doc/${doc}.json" --until 1e-12)
  if(EXISTS "${OUT}/${doc}.hem")
    message(FATAL_ERROR "a refused save still wrote ${OUT}/${doc}.hem")
  endif()
endforeach()

# --allow-outside-meshes: this command only
run_ok("${CLI}" project save "${OUT}/doc/up.json" -o "${OUT}/up.hem" --allow-outside-meshes)
if(NOT LAST MATCHES "secret\\.stl")
  message(FATAL_ERROR "the opt-in did not say which outside file it loaded:\n${LAST}")
endif()
run_ok("${CLI}" run "${OUT}/doc/abs.json" --allow-outside-meshes --cpu --steps 2 -o "${OUT}/p.csv")

# a project naming an outside file by reference: refused when opened, from anywhere
run_ok("${CLI}" project save "${OUT}/doc/up.json" -o "${OUT}/doc/ref.hem" --reference-meshes
       --allow-outside-meshes)
run_refused("${CLI}" run "${OUT}/doc/ref.hem" --cpu --steps 2 -o "${OUT}/p.csv")
run_refused("${CLI}" project export-scene "${OUT}/doc/ref.hem" -o "${OUT}/ref.json")
run_refused("${CLI}" project save "${OUT}/doc/ref.hem" -o "${OUT}/ref2.hem")
run_ok("${CLI}" project export-scene "${OUT}/doc/ref.hem" -o "${OUT}/ref.json"
       --allow-outside-meshes)

# an embedded mesh (up.hem embeds secret.stl, which the user allowed) opens anywhere: its copy
# in the mesh cache is checked against its digest
file(MAKE_DIRECTORY "${OUT}/moved")
file(COPY_FILE "${OUT}/up.hem" "${OUT}/moved/up.hem")
run_ok("${CLI}" run "${OUT}/moved/up.hem" --cpu --steps 2 -o "${OUT}/p.csv")
