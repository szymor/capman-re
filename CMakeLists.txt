cmake_minimum_required(VERSION 3.20)
project(capman VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(CAPMAN_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

add_compile_options(-Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
if(CAPMAN_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3>=3.4)
pkg_check_modules(SDL3_MIXER REQUIRED IMPORTED_TARGET sdl3-mixer>=3.2)
pkg_check_modules(ENET REQUIRED IMPORTED_TARGET libenet>=1.3)

# Game logic: pure C, no SDL, shared by the client and the server.
add_library(capman_sim STATIC
    src/sim/level.c
    src/sim/sprite.c
    src/sim/game.c
)
target_include_directories(capman_sim PUBLIC src)

# Protocol and transports: pure C11, shared by the client and the server.
add_library(capman_net STATIC
    src/net/protocol.c
    src/net/loopback.c
    src/net/client.c
    src/net/enet_host.c
    src/net/discovery.c
)
target_link_libraries(capman_net PUBLIC capman_sim PkgConfig::ENET)

# The game server: embedded in the client, and the headless capman-server.
find_package(Threads REQUIRED)
add_library(capman_server STATIC
    src/server/server.c
)
target_link_libraries(capman_server PUBLIC capman_net Threads::Threads)

add_executable(capman-server src/server/main.c)
target_link_libraries(capman-server PRIVATE capman_server)
target_compile_definitions(capman-server PRIVATE CAPMAN_SOURCE_ASSETS="${CMAKE_SOURCE_DIR}/assets")

# SDL3 client.
add_executable(capman
    src/client/main.c
    src/client/video.c
    src/client/input.c
    src/client/audio.c
    src/client/font.c
    src/client/paths.c
    src/client/render.c
    src/client/settings.c
    src/client/ui.c
    src/client/menu.c
    src/client/panel.c
    src/client/credits.c
    src/client/intro.c
    src/client/play.c
)
target_link_libraries(capman PRIVATE capman_server PkgConfig::SDL3 PkgConfig::SDL3_MIXER m)
# Fallback asset location for running from the build tree.
target_compile_definitions(capman PRIVATE CAPMAN_SOURCE_ASSETS="${CMAKE_SOURCE_DIR}/assets")

# Tests.
enable_testing()
add_executable(test_level tests/test_level.c)
target_link_libraries(test_level PRIVATE capman_sim)
if(EXISTS ${CMAKE_SOURCE_DIR}/capman/levels)
    add_test(NAME level COMMAND test_level ${CMAKE_SOURCE_DIR}/assets/levels ${CMAKE_SOURCE_DIR}/capman)
else()
    add_test(NAME level COMMAND test_level ${CMAKE_SOURCE_DIR}/assets/levels)
endif()

add_executable(test_sim tests/test_sim.c)
target_link_libraries(test_sim PRIVATE capman_sim)
add_test(NAME sim COMMAND test_sim ${CMAKE_SOURCE_DIR}/assets/levels)

add_executable(test_net tests/test_net.c)
target_link_libraries(test_net PRIVATE capman_server)
add_test(NAME net COMMAND test_net ${CMAKE_SOURCE_DIR}/assets/levels)
