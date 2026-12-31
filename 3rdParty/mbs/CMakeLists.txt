cmake_minimum_required(VERSION 3.16)
project(mbs VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
  set(MBS_TOP_LEVEL ON)
else()
  set(MBS_TOP_LEVEL OFF)
endif()

option(MBS_BUILD_TESTING "Build mbs tests and examples" ${MBS_TOP_LEVEL})
option(MBS_INSTALL "Generate mbs install rules" ${MBS_TOP_LEVEL})
option(MBS_BUILD_FUZZER "Build the libFuzzer target (Clang only)" OFF)

include(FetchContent)
if(NOT TARGET nlohmann_json::nlohmann_json)
  find_package(nlohmann_json 3.11 QUIET CONFIG)
endif()
if(NOT TARGET nlohmann_json::nlohmann_json)
  set(JSON_Install ${MBS_INSTALL} CACHE INTERNAL "")
  FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
  )
  FetchContent_MakeAvailable(nlohmann_json)
endif()

add_library(mbs STATIC
  src/text.cpp
  src/lexer.cpp
  src/builtins.cpp
  src/parser.cpp
  src/evaluator.cpp
  src/script.cpp
  src/sql.cpp
  src/check.cpp
)
add_library(mbs::mbs ALIAS mbs)
target_compile_features(mbs PUBLIC cxx_std_17)
target_include_directories(mbs
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(mbs PUBLIC nlohmann_json::nlohmann_json)
if(MSVC)
  target_compile_options(mbs PRIVATE /W4 /utf-8)
else()
  target_compile_options(mbs PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MBS_INSTALL)
  include(GNUInstallDirs)
  include(CMakePackageConfigHelpers)
  install(TARGETS mbs EXPORT mbsTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
  install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(EXPORT mbsTargets NAMESPACE mbs:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mbs)
  configure_package_config_file(cmake/mbsConfig.cmake.in ${CMAKE_CURRENT_BINARY_DIR}/mbsConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mbs)
  write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/mbsConfigVersion.cmake
    COMPATIBILITY SameMinorVersion)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/mbsConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/mbsConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mbs)
endif()

if(MBS_BUILD_FUZZER)
  target_compile_options(mbs PRIVATE -fsanitize=fuzzer-no-link,address,undefined)
  add_executable(mbs_fuzz fuzz/fuzz_mbs.cpp)
  target_compile_options(mbs_fuzz PRIVATE -fsanitize=fuzzer,address,undefined)
  target_link_options(mbs_fuzz PRIVATE -fsanitize=fuzzer,address,undefined)
  target_link_libraries(mbs_fuzz PRIVATE mbs)
endif()

if(MBS_BUILD_TESTING)
  FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.5.2
  )
  FetchContent_MakeAvailable(Catch2)

  add_executable(mbs-example examples/main.cpp)
  target_link_libraries(mbs-example PRIVATE mbs)

  add_executable(mbs_tests
    tests/test_script.cpp
    tests/test_extended.cpp
    tests/test_core.cpp
    tests/test_api.cpp
    tests/test_language.cpp
    tests/test_check.cpp
    tests/test_fixtures.cpp
  )
  target_compile_definitions(mbs_tests PRIVATE MBS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  if(MSVC)
    target_compile_options(mbs_tests PRIVATE /utf-8)
  endif()
  target_link_libraries(mbs_tests PRIVATE mbs Catch2::Catch2WithMain)
  enable_testing()
  add_test(NAME mbs_tests COMMAND mbs_tests)
endif()
