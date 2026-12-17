# unit.cli_record: hem-cli run --record keeps a field plane in the project while the run goes
# on (frames compressed on a worker thread), and project export-recording replays every frame.
# -DCLI=<hem-cli> -DEXAMPLES=<examples> -DOUT=<folder>
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/frames")
set(S "${EXAMPLES}/plane_wave_sphere.json")
execute_process(COMMAND "${CLI}" run "${S}" --cpu --steps 60 --record z:0:6
                        --record-error-h 1e-7 --save-project "${OUT}/rec.hem"
                        -o "${OUT}/p.csv" --out-dir "${OUT}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "run --record failed (${rc})\n${out}\n${err}")
endif()
execute_process(COMMAND "${CLI}" project export-recording "${OUT}/rec.hem" --out-dir
                        "${OUT}/frames" --component Ez --format csv
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "export-recording failed (${rc})\n${out}\n${err}")
endif()
file(GLOB frames "${OUT}/frames/frame_*.csv")
list(LENGTH frames n)
if(NOT n EQUAL 7)
  message(FATAL_ERROR "${n} frames, not 7 (steps 0, 10, ... 60)")
endif()
file(READ "${OUT}/frames/recording.json" j)
string(JSON bound GET "${j}" error_bound)
if(NOT bound EQUAL 0)
  message(FATAL_ERROR "E was asked for exactly, but its bound is ${bound}")
endif()
# a recording needs a project to go into, and a plane inside the grid
foreach(bad "--record;z:0" "--record;q:0;--save-project;${OUT}/x.hem"
        "--record;z:9;--save-project;${OUT}/x.hem")
  execute_process(COMMAND "${CLI}" run "${S}" --cpu --steps 2 ${bad} -o "${OUT}/q.csv"
                  RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
  if(rc EQUAL 0)
    message(FATAL_ERROR "run ${bad} was not refused")
  endif()
endforeach()
