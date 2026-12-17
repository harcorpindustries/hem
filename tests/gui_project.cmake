# gui.project_*: run the app on a project or a settings folder, check that it exits cleanly,
# said what it was meant to (EXPECT, a regular expression, or "") and wrote the screenshot.
# -DHEM=<hem> -DCONFIG=<settings folder> -DSHOT=<png> -DEXPECT=<regex> -DARGS=<a;b;...>
file(REMOVE "${SHOT}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "HEM_CONFIG_DIR=${CONFIG}" "${HEM}" ${ARGS}
                        --screenshot "${SHOT}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "hem failed (${rc}): ${ARGS}\n${out}\n${err}")
endif()
if(NOT EXPECT STREQUAL "" AND NOT "${out}${err}" MATCHES "${EXPECT}")
  message(FATAL_ERROR "hem did not say '${EXPECT}':\n${out}\n${err}")
endif()
if("${out}${err}" MATCHES "Could not open|cannot resume|cannot replay")
  message(FATAL_ERROR "hem could not open the project:\n${out}\n${err}")
endif()
if(NOT EXISTS "${SHOT}")
  message(FATAL_ERROR "no screenshot ${SHOT}")
endif()
