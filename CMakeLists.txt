cmake_minimum_required(VERSION 3.16)
project(scorched_linux VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

# Everything except the window/audio device is SDL-free, so the simulation can be tested headless.
add_library(scorched_core STATIC
  src/core/weapons.cpp src/core/config.cpp src/core/terrain.cpp src/core/physics.cpp
  src/core/game.cpp src/core/ai.cpp src/core/audio.cpp src/core/i18n.cpp
  src/render/renderer.cpp src/render/layout.cpp src/render/font.cpp src/render/typeface.cpp src/render/soil.cpp src/app/app.cpp)
target_include_directories(scorched_core PUBLIC src)

# FreeType rasterizes the UI font (libfreetype-dev).
find_package(Freetype REQUIRED)
target_link_libraries(scorched_core PUBLIC Freetype::Freetype)

find_package(SDL2 QUIET)
if(SDL2_FOUND)
  add_executable(scorched-earth src/platform/main_sdl.cpp)
  if(TARGET SDL2::SDL2)
    target_link_libraries(scorched-earth PRIVATE scorched_core SDL2::SDL2)
  else()
    target_include_directories(scorched-earth PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(scorched-earth PRIVATE scorched_core ${SDL2_LIBRARIES})
  endif()
  install(TARGETS scorched-earth RUNTIME DESTINATION bin)

  # Mouse mapping through a real SDL renderer with a logical size (dummy video driver).
  add_executable(sdl_mouse_test tests/sdl_mouse_test.cpp)
  if(TARGET SDL2::SDL2)
    target_link_libraries(sdl_mouse_test PRIVATE scorched_core SDL2::SDL2)
  else()
    target_include_directories(sdl_mouse_test PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(sdl_mouse_test PRIVATE scorched_core ${SDL2_LIBRARIES})
  endif()
else()
  message(WARNING "SDL2 not found: install libsdl2-dev to build the game executable (tests still build).")
endif()

install(DIRECTORY assets/ DESTINATION share/scorched-linux/assets)

# Headless tools / tests (no SDL needed)
add_executable(core_test tests/core_test.cpp)
target_link_libraries(core_test PRIVATE scorched_core)
add_executable(ai_probe tests/ai_probe.cpp)
target_link_libraries(ai_probe PRIVATE scorched_core)
add_executable(screens tests/screens.cpp)
target_link_libraries(screens PRIVATE scorched_core)

enable_testing()
add_test(NAME core COMMAND core_test ${CMAKE_SOURCE_DIR}/assets)
if(TARGET sdl_mouse_test)
  add_test(NAME sdl_mouse COMMAND sdl_mouse_test)
  set_tests_properties(sdl_mouse PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy")
endif()
