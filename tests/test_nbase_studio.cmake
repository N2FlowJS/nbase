if(NOT DEFINED PROG)
  message(FATAL_ERROR "PROG must be defined")
endif()

execute_process(COMMAND "${PROG}" --version RESULT_VARIABLE RC_VER OUTPUT_VARIABLE OUT_VER OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT RC_VER EQUAL 0 OR NOT OUT_VER MATCHES "^nbase-studio v")
  message(FATAL_ERROR "nbase-studio --version failed (${RC_VER}): ${OUT_VER}")
endif()

execute_process(COMMAND "${PROG}" --help RESULT_VARIABLE RC_HELP OUTPUT_VARIABLE OUT_HELP)
if(NOT RC_HELP EQUAL 0 OR NOT OUT_HELP MATCHES "Usage:")
  message(FATAL_ERROR "nbase-studio --help failed (${RC_HELP}): ${OUT_HELP}")
endif()

set(TEST_DATA_DIR "${CMAKE_CURRENT_BINARY_DIR}/nbase_studio_smoke_data")
file(REMOVE_RECURSE "${TEST_DATA_DIR}")
file(MAKE_DIRECTORY "${TEST_DATA_DIR}")

execute_process(
  COMMAND "${PROG}" --data-dir "${TEST_DATA_DIR}" --port 1399 --dim 256 --dump-status
  RESULT_VARIABLE RC_STAT
  OUTPUT_VARIABLE OUT_STAT
  ERROR_VARIABLE ERR_STAT
)
if(NOT RC_STAT EQUAL 0)
  message(FATAL_ERROR "nbase-studio --dump-status failed (${RC_STAT}): ${ERR_STAT}")
endif()

string(JSON ST_NAME GET "${OUT_STAT}" "name")
string(JSON ST_NUI_TYPE TYPE "${OUT_STAT}" "nui")
string(JSON ST_PORT GET "${OUT_STAT}" "port")
string(JSON ST_DIM GET "${OUT_STAT}" "dim")
string(JSON ST_INIT GET "${OUT_STAT}" "initialized")
string(JSON ST_TWAL GET "${OUT_STAT}" "table_wal_bytes")
string(JSON ST_ALERT_TONE GET "${OUT_STAT}" "overview_alert" "tone")
string(JSON ST_ALERT_TITLE GET "${OUT_STAT}" "overview_alert" "title")
string(JSON ST_COLS_TYPE TYPE "${OUT_STAT}" "collections")
if(NOT ST_NAME STREQUAL "nbase-studio" OR NOT ST_NUI_TYPE STREQUAL "BOOLEAN" OR NOT ST_PORT EQUAL 1399 OR NOT ST_DIM EQUAL 256
   OR NOT ST_INIT STREQUAL "OFF" OR NOT ST_TWAL EQUAL 0 OR NOT ST_ALERT_TONE STREQUAL "neutral"
   OR NOT ST_ALERT_TITLE STREQUAL "Workspace Ready (Empty Collection)" OR NOT ST_COLS_TYPE STREQUAL "ARRAY")
  message(FATAL_ERROR "Unexpected --dump-status JSON: ${OUT_STAT}")
endif()

foreach(bad_port "0" "65536" "bad")
  execute_process(COMMAND "${PROG}" --port "${bad_port}" RESULT_VARIABLE RC_BP ERROR_VARIABLE ERR_BP)
  if(RC_BP EQUAL 0 OR NOT ERR_BP MATCHES "Invalid --port")
    message(FATAL_ERROR "Expected Invalid --port for '${bad_port}': ${RC_BP} ${ERR_BP}")
  endif()
endforeach()

foreach(bad_dim "0" "65537" "bad")
  execute_process(COMMAND "${PROG}" --dim "${bad_dim}" RESULT_VARIABLE RC_BD ERROR_VARIABLE ERR_BD)
  if(RC_BD EQUAL 0 OR NOT ERR_BD MATCHES "Invalid --dim")
    message(FATAL_ERROR "Expected Invalid --dim for '${bad_dim}': ${RC_BD} ${ERR_BD}")
  endif()
endforeach()

execute_process(COMMAND "${PROG}" --data-dir "" RESULT_VARIABLE RC_ED ERROR_VARIABLE ERR_ED)
if(RC_ED EQUAL 0 OR NOT ERR_ED MATCHES "Empty --data-dir")
  message(FATAL_ERROR "Expected Empty --data-dir rejection: ${RC_ED} ${ERR_ED}")
endif()

execute_process(COMMAND "${PROG}" --bogus RESULT_VARIABLE RC_UN ERROR_VARIABLE ERR_UN)
if(RC_UN EQUAL 0 OR NOT ERR_UN MATCHES "Unknown option")
  message(FATAL_ERROR "Expected Unknown option rejection: ${RC_UN} ${ERR_UN}")
endif()

file(REMOVE_RECURSE "${TEST_DATA_DIR}")
