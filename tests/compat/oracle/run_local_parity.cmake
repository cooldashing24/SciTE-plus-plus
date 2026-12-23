# Runs scite_oracle_dump into OUT_DIR and compares against committed goldens
# via compare_oracle.py (no GTK required).

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E remove_directory "${OUT_DIR}"
  RESULT_VARIABLE rm_rc
)
if(NOT rm_rc EQUAL 0)
  message(FATAL_ERROR "Failed to clean ${OUT_DIR}")
endif()

execute_process(
  COMMAND "${ORACLE_DUMP}" "${SCITE_PROPS_DIR}" "${REPO_ROOT}" "${OUT_DIR}"
  RESULT_VARIABLE dump_rc
)
if(NOT dump_rc EQUAL 0)
  message(FATAL_ERROR "scite_oracle_dump failed with exit code ${dump_rc}")
endif()

execute_process(
  COMMAND "${PYTHON_EXE}"
          "${REPO_ROOT}/tests/compat/oracle/compare_oracle.py"
          --expected "${REPO_ROOT}/tests/compat/golden"
          --actual "${OUT_DIR}"
          --expected-label committed
          --actual-label scitepp
          --allowlist "${REPO_ROOT}/tests/compat/golden/exceptions.allowlist"
          --exceptions-doc "${REPO_ROOT}/docs/compatibility/exceptions.md"
  RESULT_VARIABLE cmp_rc
)
if(NOT cmp_rc EQUAL 0)
  message(FATAL_ERROR "compare_oracle.py failed with exit code ${cmp_rc}")
endif()
