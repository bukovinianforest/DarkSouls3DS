cmake_minimum_required(VERSION 3.13)
project(BossGoalRuntime CXX)
set(CMAKE_CXX_STANDARD 17)
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_executable(boss_goal_tests test_runtime.cpp
    ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/anim/pose.cpp ${SRC}/engine/anim/animation.cpp
    ${SRC}/engine/scene/character_world.cpp ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp ${SRC}/engine/combat/combat_world.cpp
    ${SRC}/engine/combat/character_volumes.cpp ${SRC}/engine/combat/boss_actor.cpp
    ${SRC}/gameplay/boss/asylum_demon_controller.cpp ${SRC}/gameplay/boss/asylum_demon_runtime.cpp
    ${SRC}/gameplay/character/character_controller.cpp ${SRC}/gameplay/core/world_collision.cpp
    ${SRC}/gameplay/progression/progression_state.cpp ${SRC}/gameplay/progression/asylum_events.cpp)
target_include_directories(boss_goal_tests PRIVATE ${SRC})
target_compile_options(boss_goal_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(boss_goal_tests PRIVATE -fsanitize=address,undefined)
