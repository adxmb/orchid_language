# Runs the `orchid` program once and checks the result. It works the same on every platform,
# because CMake starts the program and reads the output. CTest runs it like this:
#
#   cmake -DORCHID=<program> -DSCRIPT=<file> -DARG0=<a> -DARG1=<b> -DEXPECT_EXIT=<code>
#         -DEXPECT_OUT=<regex> -DEXPECT_ERR=<regex> -DINPUT=<file> -P cli_test.cmake
#
# Only ORCHID is needed. EXPECT_EXIT is 0 when it is not given. EXPECT_OUT and EXPECT_ERR are
# regular expressions that must match standard output and standard error. NOT_OUT and
# NOT_ERR are regular expressions that must NOT match. INPUT is a file for standard input.
# The program arguments are ARG0, ARG1, ... (up to ARG9). Do not use `;` in any value.

if(NOT DEFINED ORCHID)
  message(FATAL_ERROR "cli_test.cmake: ORCHID is not set")
endif()
if(NOT DEFINED EXPECT_EXIT)
  set(EXPECT_EXIT 0)
endif()

set(command "${ORCHID}")
if(DEFINED SCRIPT)
  list(APPEND command "${SCRIPT}")
endif()
foreach(i RANGE 0 9)
  if(DEFINED ARG${i})
    list(APPEND command "${ARG${i}}")
  endif()
endforeach()

set(input_args)
if(DEFINED INPUT)
  set(input_args INPUT_FILE "${INPUT}")
endif()

execute_process(
  COMMAND ${command}
  ${input_args}
  RESULT_VARIABLE exit_code
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err)

set(problems "")
if(NOT "${exit_code}" STREQUAL "${EXPECT_EXIT}")
  string(APPEND problems "exit code is '${exit_code}', expected '${EXPECT_EXIT}'\n")
endif()
if(DEFINED EXPECT_OUT AND NOT out MATCHES "${EXPECT_OUT}")
  string(APPEND problems "standard output does not match '${EXPECT_OUT}'\n")
endif()
if(DEFINED EXPECT_ERR AND NOT err MATCHES "${EXPECT_ERR}")
  string(APPEND problems "standard error does not match '${EXPECT_ERR}'\n")
endif()
if(DEFINED NOT_OUT AND out MATCHES "${NOT_OUT}")
  string(APPEND problems "standard output matches '${NOT_OUT}', but it must not\n")
endif()
if(DEFINED NOT_ERR AND err MATCHES "${NOT_ERR}")
  string(APPEND problems "standard error matches '${NOT_ERR}', but it must not\n")
endif()

if(NOT problems STREQUAL "")
  message(FATAL_ERROR
    "${problems}--- standard output ---\n${out}\n--- standard error ---\n${err}")
endif()