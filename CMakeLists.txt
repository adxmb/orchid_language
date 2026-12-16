cmake_minimum_required(VERSION 3.21)
project(orchid VERSION 0.1.0 LANGUAGES CXX)

# PROJECT_IS_TOP_LEVEL is true when Orchid is built on its own, and false when a
# host program includes it with add_subdirectory() or FetchContent. Then the
# tests, tools and sanitizers are off by default, and nothing changes the host.
option(ORCHID_BUILD_TESTS "Build the Orchid tests" ${PROJECT_IS_TOP_LEVEL})
option(ORCHID_BUILD_TOOLS "Build the Orchid tools" ${PROJECT_IS_TOP_LEVEL})
option(ORCHID_SANITIZE "Use AddressSanitizer and UBSan in Debug builds" ${PROJECT_IS_TOP_LEVEL})

set(CMAKE_CXX_EXTENSIONS OFF)

if(PROJECT_IS_TOP_LEVEL)
  set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
  if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
  endif()
endif()

# Compiler settings for Orchid's own targets only.
add_library(orchid_options INTERFACE)
target_compile_features(orchid_options INTERFACE cxx_std_20)
if(MSVC)
  target_compile_options(orchid_options INTERFACE /W4 /permissive- /utf-8)
else()
  target_compile_options(orchid_options INTERFACE -Wall -Wextra -Wpedantic -Wshadow)
  if(ORCHID_SANITIZE)
    target_compile_options(orchid_options INTERFACE
      $<$<CONFIG:Debug>:-fsanitize=address,undefined>
      $<$<CONFIG:Debug>:-fno-omit-frame-pointer>)
    target_link_options(orchid_options INTERFACE
      $<$<CONFIG:Debug>:-fsanitize=address,undefined>)
  endif()
endif()

# The Orchid library. Host programs link to orchid::orchid.
# The public headers need only C++17; the implementation uses C++20.
add_library(orchid_lib
  src/token.cpp
  src/diagnostics.cpp
  src/lexer.cpp
  src/ast_dump.cpp
  src/parser.cpp
  src/resolver.cpp
  src/host.cpp
  src/signatures.cpp
  src/types.cpp
  src/value.cpp
  src/interpreter.cpp
  src/builtins.cpp
)
add_library(orchid::orchid ALIAS orchid_lib)
# The library file is called orchid, and so is the `orchid` program. On MSVC both would write
# `orchid.pdb` into the same folder, and a parallel build can fail with LNK1201. Give the
# library's compiler PDB a different name.
set_target_properties(orchid_lib PROPERTIES OUTPUT_NAME orchid COMPILE_PDB_NAME orchid_lib)
target_include_directories(orchid_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(orchid_lib PUBLIC cxx_std_17)
target_link_libraries(orchid_lib PRIVATE orchid_options)

# The system library. Its modules reach the operating system (Env, Process, and File).
# It is separate from the core library, so a host chooses whether to link it, and which
# modules to add. Host programs link to orchid::sys.
add_library(orchid_sys src/sys.cpp)
add_library(orchid::sys ALIAS orchid_sys)
set_target_properties(orchid_sys PROPERTIES OUTPUT_NAME orchid_sys COMPILE_PDB_NAME orchid_sys)
target_link_libraries(orchid_sys PUBLIC orchid::orchid PRIVATE orchid_options)
if(ORCHID_BUILD_TOOLS)
  add_executable(lexdump tools/lexdump.cpp)
  target_link_libraries(lexdump PRIVATE orchid::orchid orchid_options)
  add_executable(parsedump tools/parsedump.cpp)
  target_link_libraries(parsedump PRIVATE orchid::orchid orchid_options)
  add_executable(orchidcheck tools/orchidcheck.cpp)
  target_link_libraries(orchidcheck PRIVATE orchid::orchid orchid_options)
  add_executable(orchid tools/orchid.cpp)
  target_link_libraries(orchid PRIVATE orchid::orchid orchid::sys orchid_options)
  if(MSVC)
    target_link_options(orchid PRIVATE /STACK:67108864)  # 64 MB, see tools/orchid.cpp
  endif()
endif()

if(ORCHID_BUILD_TESTS)
  enable_testing()
  add_executable(lexer_tests tests/lexer_tests.cpp)
  target_link_libraries(lexer_tests PRIVATE orchid::orchid orchid_options)
  add_test(NAME lexer_tests COMMAND lexer_tests)
  add_executable(parser_tests tests/parser_tests.cpp)
  target_link_libraries(parser_tests PRIVATE orchid::orchid orchid_options)
  if(MSVC)
    # MSVC Debug frames are large, and the default stack is 1 MB. The limit tests nest
    # deeply, so give this test program 8 MB, as Linux and macOS have.
    target_link_options(parser_tests PRIVATE /STACK:8388608)
  endif()
  add_test(NAME parser_tests COMMAND parser_tests)
  add_executable(resolver_tests tests/resolver_tests.cpp)
  target_link_libraries(resolver_tests PRIVATE orchid::orchid orchid_options)
  add_test(NAME resolver_tests COMMAND resolver_tests)
  add_executable(types_tests tests/types_tests.cpp)
  target_link_libraries(types_tests PRIVATE orchid::orchid orchid_options)
  add_test(NAME types_tests COMMAND types_tests)
  add_executable(signatures_tests tests/signatures_tests.cpp)
  target_link_libraries(signatures_tests PRIVATE orchid::orchid orchid_options)
  add_test(NAME signatures_tests COMMAND signatures_tests)
  add_executable(host_tests tests/host_tests.cpp)
  target_link_libraries(host_tests PRIVATE orchid::orchid orchid_options)
  add_test(NAME host_tests COMMAND host_tests)
  add_executable(sys_tests tests/sys_tests.cpp)
  target_link_libraries(sys_tests PRIVATE orchid::sys orchid_options)
  add_test(NAME sys_tests COMMAND sys_tests)
  add_executable(interpreter_tests tests/interpreter_tests.cpp)
  target_link_libraries(interpreter_tests PRIVATE orchid::orchid orchid_options)
  if(MSVC)
    target_link_options(interpreter_tests PRIVATE /STACK:8388608)
  endif()
  add_test(NAME interpreter_tests COMMAND interpreter_tests)
  # The interpreter must run the example program and print the right result.
  add_test(NAME example_runs COMMAND orchid ${CMAKE_CURRENT_SOURCE_DIR}/examples/people.orch)
  set_tests_properties(example_runs PROPERTIES
    PASS_REGULAR_EXPRESSION "adult: Cy.*Total area: 9.0.*\\[20, 40\\].*Sum: 499500")
  # Tests of the `orchid` program: arguments, output, and exit codes. See tests/cli_test.cmake.
  # orchid_cli_test(NAME SCRIPT file [ARGS a b ...] [EXIT n] [OUT regex] [ERR regex]
  #                 [NOT_OUT regex] [NOT_ERR regex] [INPUT file] [ENV NAME=value ...])
  function(orchid_cli_test name)
    cmake_parse_arguments(T "" "SCRIPT;EXIT;OUT;ERR;NOT_OUT;NOT_ERR;INPUT" "ARGS;ENV" ${ARGN})
    set(defs "-DORCHID=$<TARGET_FILE:orchid>")
    if(T_SCRIPT)
      list(APPEND defs "-DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/${T_SCRIPT}")
    endif()
    set(i 0)
    foreach(a IN LISTS T_ARGS)
      list(APPEND defs "-DARG${i}=${a}")
      math(EXPR i "${i} + 1")
    endforeach()
    foreach(var EXIT OUT ERR NOT_OUT NOT_ERR)
      if(DEFINED T_${var})
        if(var STREQUAL "EXIT")
          list(APPEND defs "-DEXPECT_EXIT=${T_${var}}")
        elseif(var STREQUAL "OUT" OR var STREQUAL "ERR")
          list(APPEND defs "-DEXPECT_${var}=${T_${var}}")
        else()
          list(APPEND defs "-D${var}=${T_${var}}")
        endif()
      endif()
    endforeach()
    if(T_INPUT)
      list(APPEND defs "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/${T_INPUT}")
    endif()
    add_test(NAME ${name}
      COMMAND ${CMAKE_COMMAND} ${defs} -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_test.cmake)
    if(T_ENV)
      set_tests_properties(${name} PROPERTIES ENVIRONMENT "${T_ENV}")
    endif()
  endfunction()

  orchid_cli_test(cli_runs_a_file SCRIPT tests/cli/hello.orch OUT "hello")
  orchid_cli_test(cli_passes_arguments SCRIPT tests/cli/args.orch ARGS one "two words" three
    OUT "count: 3.*one.*two words.*three")
  orchid_cli_test(cli_has_no_arguments_by_default SCRIPT tests/cli/args.orch OUT "count: 0")
  orchid_cli_test(cli_reads_a_program_from_stdin_with_a_dash INPUT tests/cli/args.orch
    ARGS - x y OUT "count: 2.*x.*y")
  orchid_cli_test(cli_reads_environment_variables SCRIPT tests/cli/env_get.orch
    OUT "var: from the test" ENV "ORCHID_CLI_TEST_VAR=from the test")
  orchid_cli_test(cli_reports_a_runtime_error_with_exit_code_1 SCRIPT tests/cli/runtime_error.orch
    EXIT 1 OUT "before" NOT_OUT "after" ERR "division by zero")
  orchid_cli_test(cli_reports_a_syntax_error_with_exit_code_1 SCRIPT tests/cli/syntax_error.orch
    EXIT 1 ERR "error")
  orchid_cli_test(cli_cannot_open_a_missing_file SCRIPT tests/cli/does_not_exist.orch
    EXIT 2 ERR "cannot open")
  orchid_cli_test(cli_refuses_an_unknown_option ARGS --nonsense EXIT 2 ERR "unknown option.*usage")
  orchid_cli_test(cli_prints_help ARGS --help OUT "usage: orchid")
  # Process: exit codes and standard streams.
  orchid_cli_test(cli_process_exit_gives_its_code SCRIPT tests/cli/exit3.orch
    EXIT 3 OUT "start" NOT_OUT "never")
  orchid_cli_test(cli_process_exit_0_stops_the_script SCRIPT tests/cli/exit0.orch
    EXIT 0 OUT "stopping early" NOT_OUT "never")
  orchid_cli_test(cli_process_exit_works_in_a_callback SCRIPT tests/cli/exit_in_function.orch
    EXIT 42 OUT "1.*2" NOT_OUT "3|never")
  orchid_cli_test(cli_process_exit_refuses_a_bad_code SCRIPT tests/cli/exit_bad_code.orch
    EXIT 1 ERR "exit code must be from 0 to 255")
  orchid_cli_test(cli_process_read_line_reads_standard_input SCRIPT tests/cli/echo_lines.orch
    INPUT tests/cli/input.txt OUT "got: alpha.*got: beta.*got: gamma.*lines: 3")
  orchid_cli_test(cli_process_read_line_sees_the_end_of_input SCRIPT tests/cli/echo_lines.orch
    INPUT tests/cli/empty.txt OUT "lines: 0")
  orchid_cli_test(cli_process_read_all_reads_standard_input SCRIPT tests/cli/read_all.orch
    INPUT tests/cli/input.txt OUT "length: 17")
  orchid_cli_test(cli_process_eprint_uses_standard_error SCRIPT tests/cli/eprint.orch
    ERR "goes to standard error" NOT_ERR "standard output" OUT "goes to standard output"
    NOT_OUT "standard error")
  # File: files in the build folder. A failure is a value, and a mistake is a script error.
  orchid_cli_test(cli_file_works_with_a_file SCRIPT tests/cli/files.orch
    ARGS "${CMAKE_CURRENT_BINARY_DIR}"
    OUT "exists before: false.*exists after: true.*read: 8 bytes.*exists at the end: false")
  orchid_cli_test(cli_file_errors_are_values SCRIPT tests/cli/file_missing.orch
    ARGS "${CMAKE_CURRENT_BINARY_DIR}" EXIT 4 ERR "cannot read.*no such file" NOT_OUT "never")
  orchid_cli_test(cli_file_mistakes_are_script_errors SCRIPT tests/cli/file_type_error.orch
    EXIT 1 ERR "File.read: argument 1: expected string")
  # The example program that uses Env, File, and Process.
  orchid_cli_test(example_notes SCRIPT examples/notes.orch ARGS "${CMAKE_CURRENT_BINARY_DIR}"
    OUT "Notes.*buy milk.*write more tests.*done")
  orchid_cli_test(example_notes_title_from_the_environment SCRIPT examples/notes.orch
    ARGS "${CMAKE_CURRENT_BINARY_DIR}" ENV "ORCHID_NOTES_TITLE=Shopping"
    OUT "Shopping.*buy milk.*done" NOT_OUT "Notes")
  orchid_cli_test(example_notes_stops_when_the_folder_is_missing SCRIPT examples/notes.orch
    ARGS "${CMAKE_CURRENT_BINARY_DIR}/no_such_folder" EXIT 1
    ERR "error: cannot write.*the folder does not exist" NOT_OUT "done")
  # The check tool must accept the example program.
  add_test(NAME example_checks COMMAND orchidcheck ${CMAKE_CURRENT_SOURCE_DIR}/examples/geometry.orch)
endif()
