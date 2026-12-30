if(NOT DEFINED PROG)
  message(FATAL_ERROR "PROG is required")
endif()

execute_process(
  COMMAND "${PROG}" --version
  OUTPUT_VARIABLE VER_OUT
  RESULT_VARIABLE VER_RC
  OUTPUT_STRIP_TRAILING_WHITESPACE
)
if(NOT VER_RC EQUAL 0)
  message(FATAL_ERROR "nbase-mcp --version failed with exit code ${VER_RC}")
endif()
if(NOT VER_OUT MATCHES "^nbase-mcp ")
  message(FATAL_ERROR "Unexpected --version output: ${VER_OUT}")
endif()

set(REQ_FILE "${CMAKE_CURRENT_BINARY_DIR}/nbase_mcp_smoke_req.jsonl")
file(WRITE "${REQ_FILE}"
  "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{}}\n"
  "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"ping\"}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/list\"}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_nonexistent\",\"arguments\":{}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_search_text\",\"arguments\":{\"query\":\"\"}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_patch_memory\",\"arguments\":{\"id\":1,\"text\":\"\"}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_search_hybrid\",\"arguments\":{\"vector\":[1,0,0],\"query\":\"\"}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_create_table\",\"arguments\":{\"name\":\"bad/table\"}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_upsert_row\",\"arguments\":{\"table\":\"kv_state\",\"pk\":\"\"}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_upsert_row\",\"arguments\":{\"table\":\"kv_state\",\"pk\":\"k1\",\"fields\":\"bad\"}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_query_rows\",\"arguments\":{\"table\":\"kv_state\",\"limit\":5000}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":13,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_table_checkpoint\",\"arguments\":{\"table\":\"bad/table\"}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":14,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_table_compact\",\"arguments\":{\"table\":\"\"}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":15,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_create_collection\",\"arguments\":{\"name\":\"c1\",\"dim\":99999}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":16,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_create_collection\",\"arguments\":{\"name\":\"c1\",\"dim\":3,\"metric\":\"invalid\"}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":17,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_collection_stats\",\"arguments\":{\"name\":\"../bad\"}}}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":18,\"method\":\"tools/call\",\"params\":{\"name\":\"nbase_delete_collection\",\"arguments\":{\"name\":\"default\"}}}\n"
  "{\"jsonrpc\":\"2.0\",\"params\":{\"name\":\"nbase_nonexistent\",\"arguments\":{\"method\":\"ping\",\"id\":999}},\"id\":\"req\\\"19\",\"method\":\"tools/call\"}\n"
  "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"unknown/method\"}\n"
)

execute_process(
  COMMAND "${PROG}"
  INPUT_FILE "${REQ_FILE}"
  OUTPUT_VARIABLE MCP_OUT
  RESULT_VARIABLE MCP_RC
)
file(REMOVE "${REQ_FILE}")

if(NOT MCP_RC EQUAL 0)
  message(FATAL_ERROR "nbase-mcp exited with code ${MCP_RC}")
endif()

if(NOT MCP_OUT MATCHES "\"protocolVersion\":\"2024-11-05\"")
  message(FATAL_ERROR "Missing protocolVersion in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":2,\"result\":\\{\\}")
  message(FATAL_ERROR "Missing ping response in output:\n${MCP_OUT}")
endif()
string(REGEX MATCHALL "\"name\":\"nbase_[^\"]+\"" TOOL_MATCHES "${MCP_OUT}")
list(LENGTH TOOL_MATCHES TOOL_COUNT)
if(NOT TOOL_COUNT EQUAL 32)
  message(FATAL_ERROR "Expected 32 MCP tools, got ${TOOL_COUNT}:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":4,\"result\":\\{\"content\":\\[\\{\"type\":\"text\",\"text\":\"Unknown tool\"\\}\\],\"isError\":true\\}")
  message(FATAL_ERROR "Missing unknown tool error response in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":5,\"error\":\\{\"code\":-32601")
  message(FATAL_ERROR "Missing -32601 method-not-found response in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":6,.*Invalid or too-large search query")
  message(FATAL_ERROR "Missing empty search_text query rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":7,.*Invalid or too-large text")
  message(FATAL_ERROR "Missing empty patch_memory text rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":8,.*Invalid or too-large hybrid query")
  message(FATAL_ERROR "Missing empty search_hybrid query rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":9,.*Invalid table name")
  message(FATAL_ERROR "Missing invalid table name rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":10,.*Invalid or too-large row pk")
  message(FATAL_ERROR "Missing empty row pk rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":11,.*Invalid or too-large table upsert payload")
  message(FATAL_ERROR "Missing malformed fields object rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":12,.*Invalid limit")
  message(FATAL_ERROR "Missing out-of-range query_rows limit rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":13,.*Invalid table name")
  message(FATAL_ERROR "Missing invalid table_checkpoint table name rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":14,.*Invalid table name")
  message(FATAL_ERROR "Missing empty table_compact table name rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":15,.*Invalid dim")
  message(FATAL_ERROR "Missing out-of-range dim rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":16,.*Invalid metric")
  message(FATAL_ERROR "Missing invalid metric rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":17,.*Invalid collection name")
  message(FATAL_ERROR "Missing invalid collection_stats name rejection in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":18,.*cannot delete 'default'")
  message(FATAL_ERROR "Missing default delete_collection guard in output:\n${MCP_OUT}")
endif()
if(NOT MCP_OUT MATCHES "\"id\":\"req\\\\\"19\",.*Unknown tool")
  message(FATAL_ERROR "Top-level JSON-RPC method/id parsing regression in output:\n${MCP_OUT}")
endif()

execute_process(COMMAND "${PROG}" --url "http://" RESULT_VARIABLE BAD_URL_RC ERROR_VARIABLE BAD_URL_ERR)
if(BAD_URL_RC EQUAL 0 OR NOT BAD_URL_ERR MATCHES "Invalid --url")
  message(FATAL_ERROR "Expected invalid --url rejection: ${BAD_URL_RC} ${BAD_URL_ERR}")
endif()

execute_process(COMMAND "${PROG}" --url "http://127.0.0.1:70000" RESULT_VARIABLE BAD_PORT_RC ERROR_VARIABLE BAD_PORT_ERR)
if(BAD_PORT_RC EQUAL 0 OR NOT BAD_PORT_ERR MATCHES "Invalid --url")
  message(FATAL_ERROR "Expected out-of-range --url port rejection: ${BAD_PORT_RC} ${BAD_PORT_ERR}")
endif()

execute_process(COMMAND "${PROG}" --api-key RESULT_VARIABLE MISS_KEY_RC ERROR_VARIABLE MISS_KEY_ERR)
if(MISS_KEY_RC EQUAL 0 OR NOT MISS_KEY_ERR MATCHES "Missing value for --api-key")
  message(FATAL_ERROR "Expected missing --api-key value rejection: ${MISS_KEY_RC} ${MISS_KEY_ERR}")
endif()

message(STATUS "nbase-mcp smoke test passed (${VER_OUT}, ${TOOL_COUNT} tools)")
