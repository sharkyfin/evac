cmake_minimum_required(VERSION 3.24)
project(EVAC LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_library(evac_core
  core/world.cpp
  core/scenario.cpp
  core/events.cpp
  core/knowledge.cpp
  core/perception.cpp
  core/routing.cpp
  core/movement.cpp
  core/simulation.cpp
  core/analytics.cpp
)
target_include_directories(evac_core PUBLIC core graphs)
target_compile_options(evac_core PRIVATE -Wall -Wextra -Wpedantic)
add_library(evac_experiment app/experiment.cpp)
target_include_directories(evac_experiment PUBLIC app)
target_link_libraries(evac_experiment PUBLIC evac_core)
target_compile_options(evac_experiment PRIVATE -Wall -Wextra -Wpedantic)
if(EMSCRIPTEN)
  add_executable(engine app/web.cpp)
  target_link_libraries(engine PRIVATE evac_experiment)
  target_link_options(engine PRIVATE --bind --no-entry -sMODULARIZE=1 -sEXPORT_ES6=1 -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1)
  set_target_properties(engine PROPERTIES SUFFIX ".mjs" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/web/public/wasm")
else()
  add_executable(evac app/main.cpp)
  target_link_libraries(evac PRIVATE evac_experiment)
  add_executable(evac_series app/series.cpp)
  target_link_libraries(evac_series PRIVATE evac_experiment)
  include(CTest)
  if(BUILD_TESTING)
    add_executable(evac_tests tests/core.cpp)
    target_link_libraries(evac_tests PRIVATE evac_experiment)
    foreach(suite integration generation stairs evacuation perception routing movement conflicts events incidents diagnostics scenario knowledge strategy experiment contracts)
      add_test(NAME ${suite} COMMAND evac_tests ${suite})
    endforeach()
  endif()
endif()
