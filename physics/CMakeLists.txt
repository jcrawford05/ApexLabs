cmake_minimum_required(VERSION 3.20)

# apex_physics: the C++ port of the Python reference model in physics/py.
# Pure C++17 (no SDL, ImGui or SQLite) so it builds into the desktop app and
# runs headless for the golden parity tests. Builds standalone:
#
#   cmake -S physics -B physics/build
#   cmake --build physics/build --config Release
#   ctest --test-dir physics/build -C Release --output-on-failure
#
# or as a subdirectory of the desktop app (add_subdirectory(../physics ...)).
project(ApexPhysics VERSION 0.1.0 LANGUAGES CXX)

if(NOT CMAKE_CXX_STANDARD)
  set(CMAKE_CXX_STANDARD 17)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_apex_physics_top ON)
else()
  set(_apex_physics_top OFF)
endif()
option(APEX_PHYSICS_BUILD_TESTS "Build the golden parity tests and apexsim" ${_apex_physics_top})

include(FetchContent)

# nlohmann_json, the same release as database/ (reused when the parent already has it).
if(NOT TARGET nlohmann_json::nlohmann_json)
  set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "")
  set(JSON_BuildTests OFF CACHE INTERNAL "")
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

add_library(apex_physics STATIC
  src/aero.cpp
  src/conditions.cpp
  src/mass.cpp
  src/powertrain.cpp
  src/solver.cpp
  src/straight_line.cpp
  src/tire.cpp
  src/track.cpp
  src/types.cpp
  src/io/params_json.cpp)
target_include_directories(apex_physics PUBLIC include)
target_link_libraries(apex_physics PRIVATE nlohmann_json::nlohmann_json)
target_compile_features(apex_physics PUBLIC cxx_std_17)

# Parity with Python needs plain IEEE double arithmetic: no fused multiply-add
# contraction and no fast-math reassociation.
if(MSVC)
  target_compile_options(apex_physics PRIVATE /W4 /utf-8 /fp:precise)
else()
  target_compile_options(apex_physics PRIVATE -Wall -Wextra -ffp-contract=off)
endif()

if(APEX_PHYSICS_BUILD_TESTS)
  # doctest is a single header; fetch just that file.
  FetchContent_Declare(doctest
    URL https://raw.githubusercontent.com/doctest/doctest/v2.4.11/doctest/doctest.h
    DOWNLOAD_NO_EXTRACT TRUE)
  FetchContent_MakeAvailable(doctest)

  add_executable(apex_physics_tests tests/golden_parity_test.cpp)
  target_include_directories(apex_physics_tests PRIVATE ${doctest_SOURCE_DIR})
  target_link_libraries(apex_physics_tests PRIVATE apex_physics nlohmann_json::nlohmann_json)
  target_compile_definitions(apex_physics_tests PRIVATE
    APEX_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")

  add_executable(apexsim tools/apexsim.cpp)
  target_link_libraries(apexsim PRIVATE apex_physics)
  target_compile_definitions(apexsim PRIVATE
    APEX_PHYSICS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")

  foreach(t apex_physics_tests apexsim)
    if(MSVC)
      target_compile_options(${t} PRIVATE /W4 /utf-8)
    else()
      target_compile_options(${t} PRIVATE -Wall -Wextra)
    endif()
  endforeach()

  enable_testing()
  add_test(NAME golden_parity COMMAND apex_physics_tests)
endif()
