cmake_minimum_required(VERSION 3.21)
project(rank241 VERSION 0.1.0 LANGUAGES CXX)

include(CTest)
option(RANK241_SANITIZE "Use address and undefined behavior sanitizers" OFF)
option(RANK241_GRAPH_INVARIANTS "Check graph structure after each insertion" OFF)
option(RANK241_BENCHMARKS "Build the native benchmark and isolated competitor" OFF)

add_library(rank241_options INTERFACE)
target_compile_features(rank241_options INTERFACE cxx_std_20)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(rank241_options INTERFACE
    -Wall -Wextra -Wpedantic -Wconversion -Wshadow
    -ffp-contract=off -fno-fast-math)
  if(RANK241_SANITIZE)
    target_compile_options(rank241_options INTERFACE
      -fsanitize=address,undefined -fno-omit-frame-pointer
      -fno-sanitize-recover=all)
    target_link_options(rank241_options INTERFACE -fsanitize=address,undefined)
  endif()
elseif(RANK241_SANITIZE)
  message(FATAL_ERROR "The sanitizer preset requires Clang or GCC")
endif()

set(CMAKE_CXX_EXTENSIONS OFF)
add_library(rank241_engine STATIC src/collection.cpp src/debugger.cpp src/hnsw.cpp src/planner.cpp src/storage.cpp src/version.cpp)
target_include_directories(rank241_engine PUBLIC include)
target_compile_definitions(rank241_engine PRIVATE RANK241_VERSION="${PROJECT_VERSION}")
target_link_libraries(rank241_engine PUBLIC rank241_options)
if(RANK241_GRAPH_INVARIANTS)
  target_compile_definitions(rank241_engine PRIVATE RANK241_GRAPH_INVARIANTS)
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS schemas/case-v1.json schemas/event-v1.json)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/schemas/case-v1.json" CASE_SCHEMA)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/schemas/event-v1.json" EVENT_SCHEMA)
configure_file(cli/schema_data.hpp.in generated/schema_data.hpp @ONLY)
execute_process(COMMAND git rev-parse --short=12 HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  OUTPUT_VARIABLE RANK241_REVISION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT RANK241_REVISION)
  set(RANK241_REVISION "source-archive")
else()
  execute_process(COMMAND git status --porcelain --untracked-files=normal
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE RANK241_DIRTY OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(RANK241_DIRTY)
    string(APPEND RANK241_REVISION "-dirty")
  endif()
endif()

add_executable(rank241 cli/main.cpp cli/protocol.cpp cli/grid.cpp cli/graph_smoke.cpp cli/cases.cpp cli/audit.cpp
  cli/schema.cpp cli/session.cpp)
target_compile_definitions(rank241 PRIVATE RANK241_REVISION="${RANK241_REVISION}")
target_include_directories(rank241 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(rank241 PRIVATE rank241_engine)
target_include_directories(rank241 SYSTEM PRIVATE third_party)

if(BUILD_TESTING)
  add_executable(rank241_tests tests/native.cpp)
  target_include_directories(rank241_tests PRIVATE src)
  target_link_libraries(rank241_tests PRIVATE rank241_engine)
  add_test(NAME rank241.native COMMAND rank241_tests)
  set_tests_properties(rank241.native PROPERTIES TIMEOUT 60)
  add_executable(rank241_crash_worker tests/crash_worker.cpp)
  target_link_libraries(rank241_crash_worker PRIVATE rank241_engine)
endif()

get_target_property(engine_links rank241_engine LINK_LIBRARIES)
get_target_property(option_links rank241_options INTERFACE_LINK_LIBRARIES)
if(NOT engine_links STREQUAL "rank241_options" OR option_links)
  message(FATAL_ERROR "Unexpected native engine link dependencies")
endif()
message(STATUS "Rank 241 engine links only project compile options and the C++ runtime")
if(RANK241_BENCHMARKS)
  add_subdirectory(bench)
endif()
