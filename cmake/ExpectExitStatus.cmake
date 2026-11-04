# Runs `TOOL drc [OPTIONS] BOARD`, and fails unless it exits with the status EXPECTED.
execute_process(COMMAND "${TOOL}" drc ${OPTIONS} "${BOARD}" RESULT_VARIABLE status OUTPUT_QUIET ERROR_QUIET)
if(NOT status EQUAL EXPECTED)
    message(FATAL_ERROR "`drc ${OPTIONS} ${BOARD}` exited with ${status}, not ${EXPECTED}")
endif()
