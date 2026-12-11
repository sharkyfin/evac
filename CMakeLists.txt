cmake_minimum_required(VERSION 3.24)
project(EVAC LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Раздельные файлы сохраняют возможность встраивать короткие функции при компоновке Release.
if(NOT DEFINED CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE AND NOT DEFINED CMAKE_INTERPROCEDURAL_OPTIMIZATION)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT EVAC_IPO_SUPPORTED LANGUAGES CXX)
  if(EVAC_IPO_SUPPORTED)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
  endif()
endif()

# Файлы с обобщёнными шаблонами и constexpr-определениями подключаются из заголовков.
add_library(evac_core
  src/libs/GraphRandom.cpp
  src/libs/core/Result.cpp
  src/libs/Path.cpp
  src/libs/algorithms/BfsWorkspace.cpp
  src/core/agent.cpp
  src/core/diagnostics.cpp
  src/core/world.cpp
  src/core/world_state.cpp
  src/core/generation.cpp
  src/core/scenario.cpp
  src/core/events.cpp
  src/core/knowledge.cpp
  src/core/perception.cpp
  src/core/routing.cpp
  src/core/cognition.cpp
  src/core/decision.cpp
  src/core/movement.cpp
  src/core/simulation.cpp
  src/core/analytics.cpp
)
target_include_directories(evac_core PUBLIC include src)
target_compile_options(evac_core PRIVATE -Wall -Wextra -Wpedantic)

add_library(evac_experiment src/app/experiment.cpp src/app/reachability.cpp)
target_link_libraries(evac_experiment PUBLIC evac_core)
target_compile_options(evac_experiment PRIVATE -Wall -Wextra -Wpedantic)
if(EMSCRIPTEN)
  # Исключения аллокаций обрабатываются при создании здания и выгрузке CSV.
  set_property(SOURCE src/core/world.cpp src/app/experiment.cpp src/app/web.cpp APPEND PROPERTY COMPILE_OPTIONS -fexceptions)
  add_executable(engine src/app/web.cpp)
  target_link_libraries(engine PRIVATE evac_experiment)
  target_link_options(engine PRIVATE --bind --no-entry -fexceptions -sMODULARIZE=1 -sEXPORT_ES6=1 -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1)
  set_target_properties(engine PROPERTIES
    SUFFIX ".mjs"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/public/wasm"
  )
else()
  add_executable(evac src/app/main.cpp)
  target_link_libraries(evac PRIVATE evac_experiment)
  add_executable(evac_series src/app/series.cpp)
  target_link_libraries(evac_series PRIVATE evac_experiment)
  add_executable(evac_study src/app/study.cpp)
  target_link_libraries(evac_study PRIVATE evac_experiment)
  add_executable(evac_wayfinding src/app/wayfinding.cpp)
  target_link_libraries(evac_wayfinding PRIVATE evac_experiment)
  option(BUILD_TESTING "Build the EVAC GoogleTest suite" ON)
  if(BUILD_TESTING)
    enable_testing()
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

    add_executable(evac_tests src/tests/core.cpp)
    target_link_libraries(evac_tests PRIVATE evac_experiment GTest::gtest_main)
    include(GoogleTest)
    gtest_discover_tests(evac_tests DISCOVERY_MODE PRE_TEST)
  endif()
endif()
