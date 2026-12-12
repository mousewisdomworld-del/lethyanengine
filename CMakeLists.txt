cmake_minimum_required(VERSION 3.22)
project(LethyanEngine LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(LETHYAN_BUILD_APP "Build the SDL3 sandbox app" ON)
option(LETHYAN_BUILD_GAME "Build the SDL3 game demo" ON)
option(LETHYAN_BUILD_TESTS "Build the headless tests" ON)
option(LETHYAN_BUILD_CATALOG "Build the tool that renders the city building catalog" ON)

include(FetchContent)
find_package(Threads REQUIRED)

# --- Box2D v3 (rigid bodies) -------------------------------------------------
FetchContent_Declare(
  box2d
  GIT_REPOSITORY https://github.com/erincatto/box2d.git
  GIT_TAG v3.2.0
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(box2d)

# --- Engine library (no window or graphics dependency) -----------------------
add_library(lethyan STATIC
  engine/core/job_system.cpp
  engine/materials/material.cpp
  engine/world/world.cpp
  engine/sim/cell_sim.cpp
  engine/sim/particles.cpp
  engine/physics/contour.cpp
  engine/physics/physics_world.cpp
  engine/engine.cpp)
target_include_directories(lethyan PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lethyan PUBLIC box2d::box2d Threads::Threads)
if(MSVC)
  target_compile_options(lethyan PRIVATE /W4)
else()
  target_compile_options(lethyan PRIVATE -Wall -Wextra)
endif()

# --- SDL3, for the two windowed programs ------------------------------------
if(LETHYAN_BUILD_APP OR LETHYAN_BUILD_GAME)
  find_package(SDL3 CONFIG QUIET)
  if(NOT SDL3_FOUND)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
      SDL3
      GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
      GIT_TAG release-3.4.22
      GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(SDL3)
  endif()

  # The material files are built into the executables so each runs on its own.
  file(READ ${CMAKE_CURRENT_SOURCE_DIR}/data/materials.ini LETHYAN_MATERIALS_TEXT)
  file(READ ${CMAKE_CURRENT_SOURCE_DIR}/game/data/game_materials.ini LETHYAN_GAME_MATERIALS_TEXT)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    data/materials.ini game/data/game_materials.ini)
endif()

# --- Sandbox app ---------------------------------------------------------------
if(LETHYAN_BUILD_APP)
  configure_file(engine/app/embedded_materials.h.in
                 ${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_materials.h @ONLY)

  # WIN32: a windowed program on Windows, with no console window behind it.
  add_executable(lethyan_sandbox WIN32
    engine/app/main.cpp
    engine/app/demo_scene.cpp
    engine/render/chunk_renderer.cpp)
  target_link_libraries(lethyan_sandbox PRIVATE lethyan SDL3::SDL3)
  target_include_directories(lethyan_sandbox PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
  target_compile_definitions(lethyan_sandbox PRIVATE
    LETHYAN_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_custom_command(TARGET lethyan_sandbox POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_CURRENT_SOURCE_DIR}/data $<TARGET_FILE_DIR:lethyan_sandbox>/data)
endif()

# --- Game demo -------------------------------------------------------------------
if(LETHYAN_BUILD_GAME)
  configure_file(game/game_materials.h.in
                 ${CMAKE_CURRENT_BINARY_DIR}/generated/game_materials.h @ONLY)

  add_executable(lethyan_game WIN32
    game/main.cpp
    game/game.cpp
    game/hud.cpp
    game/inventory.cpp
    game/rig.cpp
    game/scene.cpp
    game/terrain.cpp
    game/lighting.cpp
    game/buildings.cpp)
  target_link_libraries(lethyan_game PRIVATE lethyan SDL3::SDL3)
  target_include_directories(lethyan_game PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
  if(MSVC)
    target_compile_options(lethyan_game PRIVATE /W4)
  else()
    target_compile_options(lethyan_game PRIVATE -Wall -Wextra)
  endif()

  # The building review: the same game on a street of the city buildings.
  add_executable(lethyan_building_review WIN32
    game/main.cpp
    game/game.cpp
    game/hud.cpp
    game/inventory.cpp
    game/rig.cpp
    game/scene.cpp
    game/terrain.cpp
    game/lighting.cpp
    game/buildings.cpp)
  target_compile_definitions(lethyan_building_review PRIVATE LETHYAN_REVIEW)
  target_link_libraries(lethyan_building_review PRIVATE lethyan SDL3::SDL3)
  target_include_directories(lethyan_building_review PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
  if(MSVC)
    target_compile_options(lethyan_building_review PRIVATE /W4)
  else()
    target_compile_options(lethyan_building_review PRIVATE -Wall -Wextra)
  endif()
endif()

# --- Headless tests ----------------------------------------------------------
if(LETHYAN_BUILD_TESTS)
  enable_testing()
  add_executable(lethyan_tests tests/tests.cpp)
  target_link_libraries(lethyan_tests PRIVATE lethyan)
  target_compile_definitions(lethyan_tests PRIVATE
    LETHYAN_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME lethyan_tests COMMAND lethyan_tests)

  # The game's logic and drawing need no window, so they are tested too.
  add_executable(lethyan_game_tests
    tests/game_tests.cpp
    game/game.cpp
    game/hud.cpp
    game/inventory.cpp
    game/rig.cpp
    game/scene.cpp
    game/terrain.cpp
    game/lighting.cpp
    game/buildings.cpp)
  target_link_libraries(lethyan_game_tests PRIVATE lethyan)
  target_compile_definitions(lethyan_game_tests PRIVATE
    LETHYAN_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
    LETHYAN_GAME_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/game/data")
  add_test(NAME lethyan_game_tests COMMAND lethyan_game_tests)
endif()

# --- Building catalog (renders catalog/*.png; not part of the game) ----------
if(LETHYAN_BUILD_CATALOG)
  add_executable(lethyan_building_catalog
    tools/building_catalog.cpp
    game/buildings.cpp
    game/hud.cpp
    game/inventory.cpp
    game/rig.cpp)
  target_include_directories(lethyan_building_catalog PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(lethyan_building_catalog PRIVATE lethyan)
  target_compile_definitions(lethyan_building_catalog PRIVATE
    LETHYAN_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
    LETHYAN_GAME_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/game/data")
endif()
