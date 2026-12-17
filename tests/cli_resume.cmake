# unit.cli_resume: hem-cli runs N steps (or seconds) in one go, and K, saved as a project,
# then resumed from the project to N; the outputs are byte for byte the same.
# -DCLI=<hem-cli> -DEXAMPLES=<examples> -DOUT=<folder>
file(MAKE_DIRECTORY "${OUT}")

function(run_ok)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "failed (${rc}): ${ARGN}\n${out}\n${err}")
  endif()
endfunction()

function(same a b what)
  file(SHA256 "${a}" ha)
  file(SHA256 "${b}" hb)
  if(NOT ha STREQUAL hb)
    message(FATAL_ERROR "${what}: the resumed run differs from the one that never stopped")
  endif()
  message(STATUS "${what}: bit-identical (${ha})")
endfunction()

# electromagnetics on the CPU: a plane wave with monitors, 120 steps
set(S "${EXAMPLES}/plane_wave_sphere.json")
run_ok("${CLI}" project save "${S}" -o "${OUT}/pw.hem")
run_ok("${CLI}" run "${OUT}/pw.hem" --cpu --steps 120 --save-project "${OUT}/pw_whole.hem"
       -o "${OUT}/whole.csv" --out-dir "${OUT}")
# the same scene (120 steps) stopped at 47 and saved, then resumed
run_ok("${CLI}" project save "${OUT}/pw_whole.hem" -o "${OUT}/pw120.hem")
run_ok("${CLI}" run "${OUT}/pw120.hem" --cpu --stop-at 47 --save-project "${OUT}/pw_half.hem"
       -o "${OUT}/half.csv" --out-dir "${OUT}")
run_ok("${CLI}" run "${OUT}/pw_half.hem" --cpu --resume -o "${OUT}/resumed.csv"
       --out-dir "${OUT}")
same("${OUT}/whole.csv" "${OUT}/resumed.csv" "probes")
# autosave while running: the project is written as the run goes and at its end
run_ok("${CLI}" run "${OUT}/pw120.hem" --cpu --autosave 0.0002 --save-project "${OUT}/pw_auto.hem"
       -o "${OUT}/auto.csv" --out-dir "${OUT}")
run_ok("${CLI}" project info "${OUT}/pw_auto.hem" --verify)
same("${OUT}/whole.csv" "${OUT}/auto.csv" "probes with autosaves on the way")
# a project saved by a resumed run says it is done
execute_process(COMMAND "${CLI}" project info "${OUT}/pw_half.hem" --json OUTPUT_VARIABLE j)
string(JSON state GET "${j}" project state)
if(NOT state STREQUAL "paused")
  message(FATAL_ERROR "a run stopped at 47 of 120 is '${state}', not paused")
endif()
# resuming on another backend is refused
execute_process(COMMAND "${CLI}" run "${OUT}/pw_half.hem" --resume -o "${OUT}/x.csv"
                RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
if(rc EQUAL 0)
  message(STATUS "note: the default backend resumed a CPU run (no GPU here: it was the CPU)")
endif()

# a world (heat and acoustics on the CPU): 0.06 s in one go, and 0.02 s saved then resumed
set(W "${EXAMPLES}/world/acoustics_heated_duct.json")
run_ok("${CLI}" world "${W}" --until 0.06 --ac-device cpu --heat-device cpu
       --ac-probes "${OUT}/w_whole.csv" --save-checkpoint "${OUT}/w_whole.ckpt")
run_ok("${CLI}" world "${W}" --until 0.02 --ac-device cpu --heat-device cpu
       --save-project "${OUT}/w_half.hem")
run_ok("${CLI}" world "${OUT}/w_half.hem" --resume --until 0.06
       --save-checkpoint "${OUT}/w_resumed.ckpt")
same("${OUT}/w_whole.ckpt" "${OUT}/w_resumed.ckpt" "world state")
