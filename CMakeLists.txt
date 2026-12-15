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

if(ORCHID_BUILD_TOOLS)
  add_executable(lexdump tools/lexdump.cpp)
  target_link_libraries(lexdump PRIVATE orchid::orchid orchid_options)
  add_executable(parsedump tools/parsedump.cpp)
  target_link_libraries(parsedump PRIVATE orchid::orchid orchid_options)
  add_executable(orchidcheck tools/orchidcheck.cpp)
  target_link_libraries(orchidcheck PRIVATE orchid::orchid orchid_options)
  add_executable(orchid tools/orchid.cpp)
  target_link_libraries(orchid PRIVATE orchid::orchid orchid_options)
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
  # The check tool must accept the example program.
  add_test(NAME example_checks COMMAND orchidcheck ${CMAKE_CURRENT_SOURCE_DIR}/examples/geometry.orch)
endif()
