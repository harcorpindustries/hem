# gui.projects_setup: the projects and settings folders the project GUI tests open: a scene
# saved as a project, a run paused part way, a finished run with its recording, a settings
# folder whose recent projects are those three, and one with work left by a session that
# did not close. The runs are on the GPU, as the app resumes them.
# -DCLI=<hem-cli> -DEXAMPLES=<examples> -DOUT=<folder>
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/projects" "${OUT}/cfg_recent" "${OUT}/cfg_recovery/recovery"
     "${OUT}/cfg_plain")
function(run_ok)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "failed (${rc}): ${ARGN}\n${out}\n${err}")
  endif()
endfunction()
set(S "${EXAMPLES}/pec_cavity.json")
set(P "${OUT}/projects")
run_ok("${CLI}" project save "${S}" -o "${P}/cavity.hem")
run_ok("${CLI}" run "${S}" --stop-at 300 --save-project "${P}/paused.hem"
       -o "${OUT}/a.csv" --out-dir "${OUT}")
run_ok("${CLI}" run "${S}" --steps 240 --record z:0.05:24 --save-project
       "${P}/replay.hem" -o "${OUT}/b.csv" --out-dir "${OUT}")
file(WRITE "${OUT}/cfg_recent/prefs.txt"
     "recent=${P}/replay.hem\nrecent=${P}/paused.hem\nrecent=${P}/cavity.hem\n")
file(COPY_FILE "${P}/paused.hem" "${OUT}/cfg_recovery/recovery/autosave-1.hem")
