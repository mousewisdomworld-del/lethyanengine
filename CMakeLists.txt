cmake_minimum_required(VERSION 3.22)
project(LethyanEngine LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(LETHYAN_BUILD_APP "Build the SDL3 sandbox app" ON)
option(LETHYAN_BUILD_TESTS "Build the headless tests" ON)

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

# --- Sandbox app (SDL3) ------------------------------------------------------
if(LETHYAN_BUILD_APP)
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

  # Build data/materials.ini into the sandbox so the executable also runs
  # without the data folder beside it.
  file(READ ${CMAKE_CURRENT_SOURCE_DIR}/data/materials.ini LETHYAN_MATERIALS_TEXT)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS data/materials.ini)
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

# --- Headless tests ----------------------------------------------------------
if(LETHYAN_BUILD_TESTS)
  enable_testing()
  add_executable(lethyan_tests tests/tests.cpp)
  target_link_libraries(lethyan_tests PRIVATE lethyan)
  target_compile_definitions(lethyan_tests PRIVATE
    LETHYAN_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME lethyan_tests COMMAND lethyan_tests)
endif()
