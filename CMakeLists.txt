cmake_minimum_required(VERSION 3.16)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/project.conf" NBASE_META_LINES)
foreach(_line IN LISTS NBASE_META_LINES)
  if(_line MATCHES "^([A-Z_]+)=(.*)$")
    set("NBASE_META_${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}")
  endif()
endforeach()
project(libnbase VERSION ${NBASE_META_VERSION} LANGUAGES C)
add_compile_definitions(
  NBASE_COMPANY_NAME="${NBASE_META_COMPANY_NAME}"
  NBASE_PRODUCT_NAME="${NBASE_META_PRODUCT_NAME}"
  NBASE_COPYRIGHT="${NBASE_META_COPYRIGHT}"
  NBASE_LICENSE_NAME="${NBASE_META_LICENSE}"
)

include(GNUInstallDirs)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(NBASE_BUILD_TESTS "Build libnbase test suite" ON)
option(NBASE_BUILD_BENCH "Build libnbase benchmark binary" ON)
option(NBASE_BUILD_APPS "Build nbased server and nbase-cli tools" ON)
option(NBASE_ENABLE_SANITIZERS "Enable ASan and UBSan" OFF)
option(NBASE_ENABLE_TSAN "Enable ThreadSanitizer (mutually exclusive with ASan)" OFF)

if(NBASE_ENABLE_SANITIZERS AND NBASE_ENABLE_TSAN)
  message(FATAL_ERROR "NBASE_ENABLE_SANITIZERS and NBASE_ENABLE_TSAN are mutually exclusive")
endif()

if(MSVC)
  find_package(PThreads4W REQUIRED)
  set(NBASE_THREADS_LIB PThreads4W::PThreads4W)
else()
  find_package(Threads REQUIRED)
  set(NBASE_THREADS_LIB Threads::Threads)
endif()

set(NBASE_COMPILE_OPTIONS "")
set(NBASE_LINK_OPTIONS "")

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  list(APPEND NBASE_COMPILE_OPTIONS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
elseif(MSVC)
  list(APPEND NBASE_COMPILE_OPTIONS /W3 /D_CRT_SECURE_NO_WARNINGS /experimental:c11atomics)
endif()

set(NBASE_MATH_LIB "")
if(NOT MSVC)
  set(NBASE_MATH_LIB m)
endif()

if(NBASE_ENABLE_SANITIZERS)
  # Sanitized Debug builds are otherwise -O0, which makes the heavier index
  # tests far too slow for CI; -O1 keeps sanitizer coverage with usable speed.
  list(APPEND NBASE_COMPILE_OPTIONS -fsanitize=address,undefined -fno-omit-frame-pointer -O1)
  list(APPEND NBASE_LINK_OPTIONS -fsanitize=address,undefined -fno-omit-frame-pointer)
elseif(NBASE_ENABLE_TSAN)
  list(APPEND NBASE_COMPILE_OPTIONS -fsanitize=thread -fno-omit-frame-pointer)
  list(APPEND NBASE_LINK_OPTIONS -fsanitize=thread -fno-omit-frame-pointer)
endif()

add_library(nbase_obj OBJECT
  src/crc32.c
  src/distance.c
  src/store.c
  src/hnsw.c
  src/meta.c
  src/kmeans.c
  src/pq.c
  src/sq8.c
  src/bq.c
  src/bm25.c
  src/lsh.c
  src/wal.c
  src/ivfpq.c
  src/rerank.c
  src/json.c
  src/http_server.c
  src/nbase.c
  src/rel_table.c
  src/partitioned.c
  src/clustered.c
)
target_compile_definitions(nbase_obj PRIVATE NBASE_VERSION_STRING="${PROJECT_VERSION}")

set_target_properties(nbase_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(nbase_obj PRIVATE _POSIX_C_SOURCE=200809L)
if(WIN32)
  if(MSVC)
    target_compile_definitions(nbase_obj PRIVATE _WIN32_WINNT=0x0601)
  else()
    target_compile_definitions(nbase_obj PRIVATE _WIN32_WINNT=0x0601 __USE_MINGW_ANSI_STDIO=1)
  endif()
endif()
target_compile_options(nbase_obj PRIVATE ${NBASE_COMPILE_OPTIONS})
target_include_directories(nbase_obj
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)
if(MSVC)
  target_link_libraries(nbase_obj PRIVATE ${NBASE_THREADS_LIB})
endif()

set(NBASE_PLATFORM_LIBS "")
if(WIN32)
  list(APPEND NBASE_PLATFORM_LIBS ws2_32 winhttp bcrypt shell32)
endif()

add_library(nbase_static STATIC $<TARGET_OBJECTS:nbase_obj>)
set_target_properties(nbase_static PROPERTIES OUTPUT_NAME nbase)
target_include_directories(nbase_static PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(nbase_static PUBLIC ${NBASE_PLATFORM_LIBS} PRIVATE ${NBASE_MATH_LIB} ${NBASE_THREADS_LIB})
target_link_options(nbase_static INTERFACE ${NBASE_LINK_OPTIONS})

add_library(nbase_shared SHARED $<TARGET_OBJECTS:nbase_obj>)
set_target_properties(nbase_shared PROPERTIES
  OUTPUT_NAME nbase
  VERSION ${PROJECT_VERSION}
  SOVERSION 1
)
target_include_directories(nbase_shared PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(nbase_shared PRIVATE ${NBASE_MATH_LIB} ${NBASE_THREADS_LIB} ${NBASE_PLATFORM_LIBS})
target_link_options(nbase_shared PRIVATE ${NBASE_LINK_OPTIONS})

if(NBASE_BUILD_TESTS)
  enable_testing()
  add_executable(test_nbase
    tests/test_main.c
    tests/test_distance.c
    tests/test_store.c
    tests/test_hnsw.c
    tests/test_db.c
    tests/test_meta.c
    tests/test_pq.c
    tests/test_partitioned.c
    tests/test_clustered.c
    tests/test_wal.c
    tests/test_ivfpq.c
    tests/test_rerank.c
    tests/test_sq8.c
    tests/test_bq.c
    tests/test_bm25.c
    tests/test_hybrid.c
    tests/test_wiki_search.c
    tests/test_lsh.c
    tests/test_json.c
    tests/test_rel_table.c
    tests/test_server.c
    tests/test_concurrency.c
  )
  target_compile_definitions(test_nbase PRIVATE _POSIX_C_SOURCE=200809L)
  target_compile_options(test_nbase PRIVATE ${NBASE_COMPILE_OPTIONS})
  target_include_directories(test_nbase
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/tests
  )
  target_link_libraries(test_nbase PRIVATE nbase_static ${NBASE_MATH_LIB} ${NBASE_THREADS_LIB})
  target_link_options(test_nbase PRIVATE ${NBASE_LINK_OPTIONS})
  add_test(NAME nbase_suite COMMAND test_nbase)

  include(CheckLanguage)
  check_language(CXX)
  if(CMAKE_CXX_COMPILER)
    enable_language(CXX)
    add_executable(test_nbase_cpp tests/test_cpp.cpp)
    set_target_properties(test_nbase_cpp PROPERTIES
      CXX_STANDARD 17
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
    )
    target_compile_definitions(test_nbase_cpp PRIVATE _POSIX_C_SOURCE=200809L)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(test_nbase_cpp PRIVATE -Wall -Wextra -Wpedantic -Werror)
      if(NBASE_ENABLE_SANITIZERS)
        target_compile_options(test_nbase_cpp PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -O1)
      elseif(NBASE_ENABLE_TSAN)
        target_compile_options(test_nbase_cpp PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
      endif()
    endif()
    target_include_directories(test_nbase_cpp PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(test_nbase_cpp PRIVATE nbase_static ${NBASE_MATH_LIB} ${NBASE_THREADS_LIB})
    target_link_options(test_nbase_cpp PRIVATE ${NBASE_LINK_OPTIONS})
    add_test(NAME nbase_cpp_suite COMMAND test_nbase_cpp)
  endif()

  if(NOT WIN32)
    add_executable(test_backup_c tests/test_backup_c.c)
    target_compile_options(test_backup_c PRIVATE ${NBASE_COMPILE_OPTIONS})
    target_include_directories(test_backup_c PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(test_backup_c PRIVATE nbase_static m Threads::Threads)
    target_link_options(test_backup_c PRIVATE ${NBASE_LINK_OPTIONS})

    add_executable(test_cli_c tests/test_cli_c.c)
    target_compile_options(test_cli_c PRIVATE ${NBASE_COMPILE_OPTIONS})
    target_link_options(test_cli_c PRIVATE ${NBASE_LINK_OPTIONS})

    add_executable(test_nbased_c tests/test_nbased_c.c)
    target_include_directories(test_nbased_c PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_options(test_nbased_c PRIVATE ${NBASE_COMPILE_OPTIONS})
    target_link_options(test_nbased_c PRIVATE ${NBASE_LINK_OPTIONS})

    if(NBASE_BUILD_APPS)
      add_test(NAME docker_backup_suite COMMAND test_backup_c)
      set_tests_properties(docker_backup_suite PROPERTIES ENVIRONMENT "NBASE_BACKUP_BIN=$<TARGET_FILE:nbase_backup>")

      add_test(NAME cli_suite COMMAND test_cli_c)
      set_tests_properties(cli_suite PROPERTIES ENVIRONMENT "NBASE_CLI_BIN=$<TARGET_FILE:nbase_cli>")

      add_test(NAME nbased_suite COMMAND test_nbased_c)
      set_tests_properties(nbased_suite PROPERTIES ENVIRONMENT "NBASED_BIN=$<TARGET_FILE:nbased>;NBASE_STUDIO_DIR=${CMAKE_CURRENT_SOURCE_DIR}/studio")
    endif()
    find_program(NBASE_NODE_EXE node)
    if(NBASE_NODE_EXE)
      add_test(NAME nbase_vscode_ext COMMAND ${NBASE_NODE_EXE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_vscode_extension.js)
    endif()
  endif()
endif()

if(NBASE_BUILD_BENCH)
  add_executable(bench_nbase
    bench/bench_nbase.c
  )
  target_compile_definitions(bench_nbase PRIVATE _POSIX_C_SOURCE=200809L)
  target_compile_options(bench_nbase PRIVATE ${NBASE_COMPILE_OPTIONS})
  target_include_directories(bench_nbase PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  target_link_libraries(bench_nbase PRIVATE nbase_static ${NBASE_MATH_LIB} ${NBASE_THREADS_LIB})
  target_link_options(bench_nbase PRIVATE ${NBASE_LINK_OPTIONS})
endif()

if(NBASE_BUILD_APPS)
  add_executable(nbased apps/nbased.c)
  target_compile_definitions(nbased PRIVATE _POSIX_C_SOURCE=200809L)
  if(WIN32)
    target_compile_definitions(nbased PRIVATE _WIN32_WINNT=0x0601 __USE_MINGW_ANSI_STDIO=1)
    set_target_properties(nbased PROPERTIES WIN32_EXECUTABLE TRUE)
    if(MSVC)
      target_link_options(nbased PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
    else()
      target_link_options(nbased PRIVATE -mwindows)
    endif()
  endif()
  target_compile_options(nbased PRIVATE ${NBASE_COMPILE_OPTIONS})
  target_include_directories(nbased PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(nbased PRIVATE nbase_static ${NBASE_MATH_LIB} ${NBASE_THREADS_LIB} ${NBASE_PLATFORM_LIBS})
  target_link_options(nbased PRIVATE ${NBASE_LINK_OPTIONS})

  add_executable(nbase_mcp apps/nbase_mcp.c)
  set_target_properties(nbase_mcp PROPERTIES OUTPUT_NAME nbase-mcp)
  target_compile_definitions(nbase_mcp PRIVATE _POSIX_C_SOURCE=200809L)
  if(WIN32)
    target_compile_definitions(nbase_mcp PRIVATE _WIN32_WINNT=0x0601 __USE_MINGW_ANSI_STDIO=1)
  endif()
  target_compile_options(nbase_mcp PRIVATE ${NBASE_COMPILE_OPTIONS})
  target_include_directories(nbase_mcp PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  target_link_libraries(nbase_mcp PRIVATE ${NBASE_PLATFORM_LIBS})
  target_link_options(nbase_mcp PRIVATE ${NBASE_LINK_OPTIONS})
  if(NBASE_BUILD_TESTS)
    add_test(
      NAME nbase_mcp_smoke
      COMMAND ${CMAKE_COMMAND} -DPROG=$<TARGET_FILE:nbase_mcp> -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_nbase_mcp.cmake
    )
    if(NOT WIN32)
      add_test(
        NAME nbase_mcp_live
        COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_nbase_mcp_live.sh $<TARGET_FILE:nbased> $<TARGET_FILE:nbase_mcp>
      )
    endif()
  endif()

  add_executable(nbase_cli apps/nbase_cli.c)
  set_target_properties(nbase_cli PROPERTIES OUTPUT_NAME nbase-cli)
  target_compile_definitions(nbase_cli PRIVATE _POSIX_C_SOURCE=200809L)
  if(WIN32)
    target_compile_definitions(nbase_cli PRIVATE _WIN32_WINNT=0x0601 __USE_MINGW_ANSI_STDIO=1)
  endif()
  target_compile_options(nbase_cli PRIVATE ${NBASE_COMPILE_OPTIONS})
  target_include_directories(nbase_cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(nbase_cli PRIVATE nbase_static ${NBASE_MATH_LIB} ${NBASE_THREADS_LIB} ${NBASE_PLATFORM_LIBS})
  target_link_options(nbase_cli PRIVATE ${NBASE_LINK_OPTIONS})

  add_executable(nbase_backup tools/nbase_backup.c)
  set_target_properties(nbase_backup PROPERTIES OUTPUT_NAME nbase-backup)
  target_compile_definitions(nbase_backup PRIVATE _POSIX_C_SOURCE=200809L)
  if(WIN32)
    target_compile_definitions(nbase_backup PRIVATE _WIN32_WINNT=0x0601 __USE_MINGW_ANSI_STDIO=1)
  endif()
  target_compile_options(nbase_backup PRIVATE ${NBASE_COMPILE_OPTIONS})
  target_include_directories(nbase_backup PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(nbase_backup PRIVATE nbase_static ${NBASE_MATH_LIB} ${NBASE_THREADS_LIB} ${NBASE_PLATFORM_LIBS})
  target_link_options(nbase_backup PRIVATE ${NBASE_LINK_OPTIONS})

  if(WIN32)
    set(NBASE_WIN_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/assets/nbase.ico")

    set(NBASE_WIN_FILETYPE VFT_APP)
    set(NBASE_WIN_FILEDESC "nbase HTTP/WAL Vector Database Daemon")
    set(NBASE_WIN_INTERNALNAME "nbased")
    set(NBASE_WIN_ORIGNAME "nbased.exe")
    configure_file(packaging/windows/nbase.rc.in ${CMAKE_CURRENT_BINARY_DIR}/nbased.rc @ONLY)
    target_sources(nbased PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/nbased.rc)

    set(NBASE_WIN_FILEDESC "nbase Command-Line Interface & Updater")
    set(NBASE_WIN_INTERNALNAME "nbase-cli")
    set(NBASE_WIN_ORIGNAME "nbase-cli.exe")
    configure_file(packaging/windows/nbase.rc.in ${CMAKE_CURRENT_BINARY_DIR}/nbase_cli.rc @ONLY)
    target_sources(nbase_cli PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/nbase_cli.rc)

    set(NBASE_WIN_FILEDESC "nbase Backup, Verify & Restore Tool")
    set(NBASE_WIN_INTERNALNAME "nbase-backup")
    set(NBASE_WIN_ORIGNAME "nbase-backup.exe")
    configure_file(packaging/windows/nbase.rc.in ${CMAKE_CURRENT_BINARY_DIR}/nbase_backup.rc @ONLY)
    target_sources(nbase_backup PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/nbase_backup.rc)

    set(NBASE_WIN_FILEDESC "nbase MCP Stdio Server for AI Agents")
    set(NBASE_WIN_INTERNALNAME "nbase-mcp")
    set(NBASE_WIN_ORIGNAME "nbase-mcp.exe")
    configure_file(packaging/windows/nbase.rc.in ${CMAKE_CURRENT_BINARY_DIR}/nbase_mcp.rc @ONLY)
    target_sources(nbase_mcp PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/nbase_mcp.rc)

    set(NBASE_WIN_FILETYPE VFT_DLL)
    set(NBASE_WIN_FILEDESC "nbase Vector, Graph & Full-Text Engine Library")
    set(NBASE_WIN_INTERNALNAME "libnbase")
    set(NBASE_WIN_ORIGNAME "libnbase.dll")
    configure_file(packaging/windows/nbase.rc.in ${CMAKE_CURRENT_BINARY_DIR}/libnbase.rc @ONLY)
    target_sources(nbase_shared PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/libnbase.rc)
  endif()

option(NBASE_BUILD_DESKTOP "Build native C++17 nbase-studio desktop application" ON)

  install(TARGETS nbased nbase_cli nbase_backup nbase_mcp
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  )

  if(NBASE_BUILD_DESKTOP AND NOT ANDROID)
    enable_language(CXX)
    set(NBASE_NUI_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../nui/include" CACHE PATH "Path to N2FlowJS/nui include directory")
    set(NBASE_HAS_NUI FALSE)
    if(EXISTS "${NBASE_NUI_INCLUDE_DIR}/nui_tokens.h")
      set(NBASE_HAS_NUI TRUE)
    endif()
    if(WIN32)
      add_executable(nbase_studio WIN32 apps/nbase_studio.cpp)
      set_target_properties(nbase_studio PROPERTIES OUTPUT_NAME nbase-studio)
      target_compile_features(nbase_studio PRIVATE cxx_std_17)
      target_compile_definitions(nbase_studio PRIVATE _WIN32_WINNT=0x0601 __USE_MINGW_ANSI_STDIO=1)
      target_include_directories(nbase_studio PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/apps/win-studio)
      if(NBASE_HAS_NUI)
        target_include_directories(nbase_studio PRIVATE ${NBASE_NUI_INCLUDE_DIR})
        target_compile_definitions(nbase_studio PRIVATE NBASE_HAS_NUI=1)
        message(STATUS "nbase-studio: using shared nui headers from ${NBASE_NUI_INCLUDE_DIR}")
      endif()
      target_link_libraries(nbase_studio PRIVATE nbase_static ${NBASE_MATH_LIB} ${NBASE_THREADS_LIB} ws2_32 winhttp bcrypt comdlg32 shell32 user32 gdi32)
      set(NBASE_WIN_FILETYPE VFT_APP)
      set(NBASE_WIN_FILEDESC "nbase Studio Desktop Application")
      set(NBASE_WIN_INTERNALNAME "nbase-studio")
      set(NBASE_WIN_ORIGNAME "nbase-studio.exe")
      configure_file(packaging/windows/nbase.rc.in ${CMAKE_CURRENT_BINARY_DIR}/nbase_studio.rc @ONLY)
      target_sources(nbase_studio PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/nbase_studio.rc)
      install(TARGETS nbase_studio RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    else()
      find_package(PkgConfig QUIET)
      if(PkgConfig_FOUND)
        pkg_check_modules(GTK3 QUIET gtk+-3.0)
        pkg_check_modules(FONTCONFIG QUIET fontconfig)
      endif()
      if(GTK3_FOUND)
        add_executable(nbase_studio apps/nbase_studio.cpp)
        set_target_properties(nbase_studio PROPERTIES OUTPUT_NAME nbase-studio)
        target_compile_features(nbase_studio PRIVATE cxx_std_17)
        target_include_directories(nbase_studio PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/apps/linux-studio ${GTK3_INCLUDE_DIRS} ${FONTCONFIG_INCLUDE_DIRS})
        if(NBASE_HAS_NUI)
          target_include_directories(nbase_studio PRIVATE ${NBASE_NUI_INCLUDE_DIR})
          target_compile_definitions(nbase_studio PRIVATE NBASE_HAS_NUI=1)
          message(STATUS "nbase-studio: using shared nui headers from ${NBASE_NUI_INCLUDE_DIR}")
        endif()
        target_link_libraries(nbase_studio PRIVATE nbase_static m Threads::Threads ${GTK3_LIBRARIES} ${FONTCONFIG_LIBRARIES})
        target_compile_options(nbase_studio PRIVATE ${GTK3_CFLAGS_OTHER})
        install(TARGETS nbase_studio RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        install(FILES packaging/linux/nbase-studio.desktop DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/applications)
        install(FILES assets/fonts/Prompt-Regular.ttf assets/fonts/Prompt-Bold.ttf DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/nbase/fonts)
      endif()
    endif()
  elseif(NBASE_BUILD_DESKTOP AND ANDROID)
    message(STATUS "nbase-studio: skipped on Android target (desktop GTK3/Win32 only)")
  endif()

  if(NBASE_BUILD_TESTS)
    enable_language(CXX)
    add_executable(test_studio_cli tests/test_studio_cli.cpp)
    target_compile_features(test_studio_cli PRIVATE cxx_std_17)
    target_include_directories(test_studio_cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/apps)
    if(WIN32)
      target_compile_definitions(test_studio_cli PRIVATE _WIN32_WINNT=0x0601 __USE_MINGW_ANSI_STDIO=1)
    endif()
    target_link_libraries(test_studio_cli PRIVATE nbase_static ${NBASE_MATH_LIB} ${NBASE_THREADS_LIB} ${NBASE_PLATFORM_LIBS})
    if(NBASE_ENABLE_SANITIZERS)
      target_compile_options(test_studio_cli PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -O1)
      target_link_options(test_studio_cli PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    elseif(NBASE_ENABLE_TSAN)
      target_compile_options(test_studio_cli PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
      target_link_options(test_studio_cli PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
    endif()
    add_test(NAME nbase_studio_cli_suite COMMAND test_studio_cli)
    if(TARGET nbase_studio AND NOT CMAKE_CROSSCOMPILING)
      add_test(
        NAME nbase_studio_smoke
        COMMAND ${CMAKE_COMMAND} -DPROG=$<TARGET_FILE:nbase_studio> -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_nbase_studio.cmake
      )
    endif()
  endif()
endif()

if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
  set(NBASE_PC_LIBDIR "${CMAKE_INSTALL_LIBDIR}")
else()
  set(NBASE_PC_LIBDIR "\${prefix}/${CMAKE_INSTALL_LIBDIR}")
endif()

if(IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
  set(NBASE_PC_INCLUDEDIR "${CMAKE_INSTALL_INCLUDEDIR}")
else()
  set(NBASE_PC_INCLUDEDIR "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
endif()

configure_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/cmake/libnbase.pc.in
  ${CMAKE_CURRENT_BINARY_DIR}/libnbase.pc
  @ONLY
)

install(TARGETS nbase_static nbase_shared
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES include/nbase.h include/nbase.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libnbase.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
install(FILES README.md LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(DIRECTORY studio/ DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/nbase/studio)
if(WIN32)
  install(FILES assets/nbase.ico DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/nbase)
  install(FILES packaging/windows/install.ps1 packaging/windows/install.bat DESTINATION .)
else()
  install(FILES assets/nbase-256.png DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/256x256/apps RENAME nbase.png)
  install(FILES packaging/linux/nbase.service DESTINATION lib/systemd/system)
endif()

set(CPACK_PACKAGE_NAME "nbase")
set(CPACK_PACKAGE_VENDOR "n2flowjs")
set(CPACK_PACKAGE_CONTACT "n2flowjs <opensource@n2flowjs.dev>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Pure-C11/C++17 vector, metadata, graph and full-text database engine")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "nbase-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
if(WIN32)
  set(CPACK_GENERATOR "ZIP")
else()
  set(CPACK_GENERATOR "TGZ;DEB;RPM")
  set(CPACK_DEBIAN_PACKAGE_MAINTAINER "n2flowjs <opensource@n2flowjs.dev>")
  set(CPACK_DEBIAN_PACKAGE_SECTION "database")
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
  file(COPY
    "${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/postinst"
    "${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/prerm"
    DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/packaging/linux"
    FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
  )
  set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
    "${CMAKE_CURRENT_BINARY_DIR}/packaging/linux/postinst;${CMAKE_CURRENT_BINARY_DIR}/packaging/linux/prerm")
  set(CPACK_RPM_PACKAGE_LICENSE "MIT")
  set(CPACK_RPM_PACKAGE_GROUP "Applications/Databases")
  set(CPACK_RPM_PACKAGE_RELEASE "1")
  set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
  set(CPACK_RPM_POST_INSTALL_SCRIPT_FILE "${CMAKE_CURRENT_BINARY_DIR}/packaging/linux/postinst")
  set(CPACK_RPM_PRE_UNINSTALL_SCRIPT_FILE "${CMAKE_CURRENT_BINARY_DIR}/packaging/linux/prerm")
endif()
include(CPack)
