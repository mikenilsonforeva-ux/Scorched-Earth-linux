cmake_minimum_required(VERSION 3.16)
project(scorched_linux VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

option(ENABLE_SANITIZERS "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

# Everything except the window/audio device is SDL-free, so the simulation can be tested headless.
add_library(scorched_core STATIC
  src/core/weapons.cpp src/core/config.cpp src/core/terrain.cpp src/core/physics.cpp
  src/core/game.cpp src/core/ai.cpp src/core/audio.cpp
  src/render/renderer.cpp src/app/app.cpp)
target_include_directories(scorched_core PUBLIC src)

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
add_test(NAME screens COMMAND screens ${CMAKE_SOURCE_DIR}/assets ${CMAKE_CURRENT_BINARY_DIR}/screenshots)
set_tests_properties(core screens PROPERTIES TIMEOUT 120)
