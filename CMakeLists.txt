cmake_minimum_required(VERSION 3.20)
project(hero_road_native VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(HERO_ROAD_BUILD_APP "Build the SDL2 desktop frontend" ON)

add_library(hero_road_core game/battle.cpp game/level.cpp game/source_scene.cpp game/net_protocol.cpp game/net_session.cpp)
target_include_directories(hero_road_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# SDL2 is only available for the app target, so font.hpp is not part of the core library.
if(MSVC)
    target_compile_options(hero_road_core PRIVATE /W4)
else()
    target_compile_options(hero_road_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(hero_road_core_tests tests/core_tests.cpp)
    target_link_libraries(hero_road_core_tests PRIVATE hero_road_core)
    add_test(NAME core_replay_collision_combat COMMAND hero_road_core_tests)
    add_executable(hero_road_source_tests tests/source_tests.cpp)
    target_link_libraries(hero_road_source_tests PRIVATE hero_road_core)
    add_test(NAME source_level_timing_replay COMMAND hero_road_source_tests)
    add_executable(hero_road_net_tests tests/net_tests.cpp)
    target_link_libraries(hero_road_net_tests PRIVATE hero_road_core)
    add_test(NAME net_protocol_lockstep COMMAND hero_road_net_tests)
endif()
if(HERO_ROAD_BUILD_APP)
    set(SDL2_NO_MWINDOWS TRUE)
    find_package(SDL2 2.0.18 CONFIG REQUIRED)
    add_executable(hero-road platform/sdl_main.cpp platform/font.cpp platform/resource_pack.cpp
        platform/pc/host.cpp)
    target_link_libraries(hero-road PRIVATE hero_road_core SDL2::SDL2)
    target_compile_definitions(hero-road PRIVATE SDL_MAIN_HANDLED)
    if(MINGW)
        # Avoid loading another application's older MinGW runtime from PATH.
        foreach(runtime libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll)
            execute_process(COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=${runtime}
                OUTPUT_VARIABLE runtime_path OUTPUT_STRIP_TRAILING_WHITESPACE)
            if(EXISTS "${runtime_path}")
                add_custom_command(TARGET hero-road POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${runtime_path}" $<TARGET_FILE_DIR:hero-road>)
            endif()
        endforeach()
    endif()
    if(WIN32)
        add_custom_command(TARGET hero-road POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:hero-road>)
    endif()
endif()
