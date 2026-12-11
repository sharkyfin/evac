cmake_minimum_required(VERSION 3.24)
project(EVAC LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_library(evac_core
  core/world.cpp
  core/generation.cpp
  core/scenario.cpp
  core/events.cpp
  core/knowledge.cpp
  core/perception.cpp
  core/routing.cpp
  core/cognition.cpp
  core/decision.cpp
  core/movement.cpp
  core/simulation.cpp
  core/analytics.cpp
)
target_include_directories(evac_core PUBLIC core graphs)
target_compile_options(evac_core PRIVATE -Wall -Wextra -Wpedantic)
set(EVAC_SMART_POINTERS_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/../smart-pointers/include"
    CACHE PATH "Directory containing the optional lab SharedPtr.hpp")
if(EXISTS "${EVAC_SMART_POINTERS_INCLUDE}/SharedPtr.hpp")
  target_include_directories(evac_core PUBLIC "${EVAC_SMART_POINTERS_INCLUDE}")
  target_compile_definitions(evac_core PUBLIC EVAC_LAB_SHARED_PTR)
  message(STATUS "EVAC topology owner: lab SharedPtr")
else()
  message(STATUS "EVAC topology owner: std::shared_ptr (lab headers unavailable)")
endif()
add_library(evac_experiment app/experiment.cpp)
target_include_directories(evac_experiment PUBLIC app)
target_link_libraries(evac_experiment PUBLIC evac_core)
target_compile_options(evac_experiment PRIVATE -Wall -Wextra -Wpedantic)
if(EMSCRIPTEN)
  # Исключения аллокаций обрабатываются при создании здания и выгрузке CSV.
  set_property(SOURCE core/world.cpp app/experiment.cpp app/web.cpp APPEND PROPERTY COMPILE_OPTIONS -fexceptions)
  add_executable(engine app/web.cpp)
  target_link_libraries(engine PRIVATE evac_experiment)
  target_link_options(engine PRIVATE --bind --no-entry -fexceptions -sMODULARIZE=1 -sEXPORT_ES6=1 -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1)
  set_target_properties(engine PROPERTIES SUFFIX ".mjs" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/web/public/wasm")
else()
  add_executable(evac app/main.cpp)
  target_link_libraries(evac PRIVATE evac_experiment)
  add_executable(evac_series app/series.cpp)
  target_link_libraries(evac_series PRIVATE evac_experiment)
  add_executable(evac_study app/study.cpp)
  target_link_libraries(evac_study PRIVATE evac_experiment)
  add_executable(evac_wayfinding app/wayfinding.cpp)
  target_link_libraries(evac_wayfinding PRIVATE evac_core)
  include(CTest)
  if(BUILD_TESTING)
    find_package(GTest 1.17.0 EXACT CONFIG QUIET)
    if(NOT GTest_FOUND)
      include(FetchContent)
      set(BUILD_GMOCK OFF)
      set(INSTALL_GTEST OFF)
      FetchContent_Declare(googletest
        URL https://codeload.github.com/google/googletest/tar.gz/refs/tags/v1.17.0
        URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
      )
      FetchContent_MakeAvailable(googletest)
    endif()

    add_executable(evac_tests tests/core.cpp)
    target_link_libraries(evac_tests PRIVATE evac_experiment GTest::gtest_main)
    include(GoogleTest)
    gtest_discover_tests(evac_tests DISCOVERY_MODE PRE_TEST)
  endif()
endif()
