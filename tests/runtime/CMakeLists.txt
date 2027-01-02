cmake_minimum_required(VERSION 3.13)
project(DarkSoulsRuntimeTests CXX)
set(CMAKE_CXX_STANDARD 17)
add_executable(merchant_tests test_merchants.cpp ../../src/gameplay/progression/progression_state.cpp
    ../../src/gameplay/progression/asylum_events.cpp ../../src/gameplay/progression/oscar_dialogue.cpp)
target_include_directories(merchant_tests PRIVATE ../../src)
target_compile_options(merchant_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(merchant_tests PRIVATE -fsanitize=address,undefined)
add_executable(fall_damage_tests test_fall_damage.cpp ../../src/gameplay/character/character_controller.cpp)
target_include_directories(fall_damage_tests PRIVATE ../../src)
target_compile_options(fall_damage_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(fall_damage_tests PRIVATE -fsanitize=address,undefined)
add_executable(player_effects_tests test_player_effects.cpp
    ../../src/gameplay/progression/player_effects.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/character/player_items.cpp ../../src/gameplay/character/player_magic.cpp
    ../../src/gameplay/progression/asylum_events.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/engine/collision/collision_world.cpp
    ../../src/engine/collision/collision_query.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(player_effects_tests PRIVATE ../../src)
target_compile_options(player_effects_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(player_effects_tests PRIVATE -fsanitize=address,undefined)
add_executable(rc31_animation_tests test_rc31_animation.cpp ../../src/engine/anim/animation.cpp
    ../../src/engine/anim/pose.cpp ../../src/engine/anim/character.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(rc31_animation_tests PRIVATE ../../src)
target_compile_options(rc31_animation_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(rc31_animation_tests PRIVATE -fsanitize=address,undefined)
add_executable(session_log_tests test_session_logs.cpp ../../src/engine/platform/async_writer.cpp)
target_include_directories(session_log_tests PRIVATE ../../src)
target_compile_options(session_log_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(session_log_tests PRIVATE -fsanitize=address,undefined)
add_executable(rc31_collision_tests test_rc31_collision.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp)
target_include_directories(rc31_collision_tests PRIVATE ../../src)
target_compile_options(rc31_collision_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(rc31_collision_tests PRIVATE -fsanitize=address,undefined)
add_executable(rc31_owner_collision_tests test_rc31_owner_collision.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp)
target_include_directories(rc31_owner_collision_tests PRIVATE ../../src)
target_compile_options(rc31_owner_collision_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(rc31_owner_collision_tests PRIVATE -fsanitize=address,undefined)
get_target_property(OWNER_COLLISION_SOURCES rc31_owner_collision_tests SOURCES)
list(REMOVE_ITEM OWNER_COLLISION_SOURCES test_rc31_owner_collision.cpp)
add_executable(owner_collision_tests test_owner_collision.cpp ${OWNER_COLLISION_SOURCES})
target_include_directories(owner_collision_tests PRIVATE ../../src)
target_compile_options(owner_collision_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(owner_collision_tests PRIVATE -fsanitize=address,undefined)
add_executable(chest_loot_interaction_tests test_chest_loot_interaction.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp
    ../../src/gameplay/character/player_items.cpp ../../src/gameplay/character/player_magic.cpp ../../src/gameplay/progression/player_effects.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp)
target_include_directories(chest_loot_interaction_tests PRIVATE ../../src)
target_compile_options(chest_loot_interaction_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(chest_loot_interaction_tests PRIVATE -fsanitize=address,undefined)
add_executable(chest_lifecycle_tests test_chest_lifecycle.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp)
target_include_directories(chest_lifecycle_tests PRIVATE ../../src)
target_compile_options(chest_lifecycle_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(chest_lifecycle_tests PRIVATE -fsanitize=address,undefined)
add_executable(ladder_slide_tests test_ladder_slide.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/engine/anim/character.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(ladder_slide_tests PRIVATE ../../src)
target_compile_options(ladder_slide_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(ladder_slide_tests PRIVATE -fsanitize=address,undefined)
add_executable(neutral_npc_tests test_neutral_npc.cpp ../../src/gameplay/progression/progression_state.cpp
    ../../src/gameplay/progression/asylum_events.cpp ../../src/engine/combat/combat_world.cpp
    ../../src/engine/anim/character.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(neutral_npc_tests PRIVATE ../../src)
target_compile_options(neutral_npc_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(neutral_npc_tests PRIVATE -fsanitize=address,undefined)
add_executable(solaire_tests test_solaire.cpp ../../src/gameplay/progression/progression_state.cpp
    ../../src/gameplay/progression/asylum_events.cpp ../../src/gameplay/progression/oscar_dialogue.cpp
    ../../src/engine/anim/character.cpp ../../src/engine/anim/animation.cpp ../../src/engine/anim/pose.cpp
    ../../src/engine/assets/scene_file.cpp)
target_include_directories(solaire_tests PRIVATE ../../src)
target_compile_options(solaire_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(solaire_tests PRIVATE -fsanitize=address,undefined)
add_executable(hellkite_tests test_hellkite.cpp ../../src/engine/scene/character_world.cpp ../../src/gameplay/progression/progression_state.cpp
    ../../src/gameplay/character/character_controller.cpp ../../src/gameplay/core/world_collision.cpp
    ../../src/gameplay/progression/asylum_events.cpp ../../src/engine/anim/character.cpp
    ../../src/engine/anim/animation.cpp ../../src/engine/anim/pose.cpp ../../src/engine/combat/character_volumes.cpp
    ../../src/engine/combat/combat_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(hellkite_tests PRIVATE ../../src)
target_compile_options(hellkite_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(hellkite_tests PRIVATE -fsanitize=address,undefined)
add_executable(bridge_save_fixture make_bridge_save.cpp ../../src/gameplay/progression/progression_state.cpp
    ../../src/gameplay/progression/asylum_events.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp)
target_include_directories(bridge_save_fixture PRIVATE ../../src)
target_compile_options(bridge_save_fixture PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(bridge_save_fixture PRIVATE -fsanitize=address,undefined)
add_executable(solaire_save_fixture make_solaire_save.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/collision/collision_world.cpp
    ../../src/engine/collision/collision_query.cpp)
target_include_directories(solaire_save_fixture PRIVATE ../../src)
target_compile_options(solaire_save_fixture PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(solaire_save_fixture PRIVATE -fsanitize=address,undefined)
add_executable(world_save_fixture make_world_save.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp)
target_include_directories(world_save_fixture PRIVATE ../../src)
target_compile_options(world_save_fixture PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(world_save_fixture PRIVATE -fsanitize=address,undefined)
add_executable(world_object_policy_tests test_world_object_policy.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp
    ../../src/engine/anim/character.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/nav/navmesh.cpp ../../src/engine/nav/ladders.cpp)
target_include_directories(world_object_policy_tests PRIVATE ../../src)
target_compile_options(world_object_policy_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(world_object_policy_tests PRIVATE -fsanitize=address,undefined)
add_executable(humanity_persistence_tests test_humanity_persistence.cpp
    ../../src/gameplay/progression/progression_state.cpp
    ../../src/gameplay/progression/asylum_events.cpp
    ../../src/gameplay/progression/save_location.cpp
    ../../src/gameplay/progression/save_queue.cpp ../../src/gameplay/progression/save_worker_3ds.cpp)
target_include_directories(humanity_persistence_tests PRIVATE ../../src ../engine/fake_3ds)
target_compile_options(humanity_persistence_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(humanity_persistence_tests PRIVATE -fsanitize=address,undefined)
find_package(Threads REQUIRED)
target_link_libraries(humanity_persistence_tests PRIVATE Threads::Threads)
add_executable(humanity_save_fixture make_humanity_save.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp)
target_include_directories(humanity_save_fixture PRIVATE ../../src)
target_compile_options(humanity_save_fixture PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(humanity_save_fixture PRIVATE -fsanitize=address,undefined)
add_executable(humanity_input_tests test_humanity_input.cpp)
target_include_directories(humanity_input_tests PRIVATE ../../src)
target_compile_options(humanity_input_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(humanity_input_tests PRIVATE -fsanitize=address,undefined)
add_executable(falling_policy_tests test_falling_policy.cpp ../../src/gameplay/character/character_controller.cpp ../../src/engine/anim/character.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(falling_policy_tests PRIVATE ../../src)
target_compile_options(falling_policy_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(falling_policy_tests PRIVATE -fsanitize=address,undefined)
add_executable(linear_observer_tests test_linear_observer.cpp)
add_executable(queued_hold_tests test_queued_hold.cpp)
target_include_directories(queued_hold_tests PRIVATE ../../src)
target_compile_options(queued_hold_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(queued_hold_tests PRIVATE -fsanitize=address,undefined)
target_include_directories(linear_observer_tests PRIVATE ../../src)
target_compile_options(linear_observer_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(linear_observer_tests PRIVATE -fsanitize=address,undefined)
add_executable(runtime_lifecycle_tests test_lifecycle.cpp)
target_include_directories(runtime_lifecycle_tests PRIVATE ../../src)
target_compile_options(runtime_lifecycle_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(runtime_lifecycle_tests PRIVATE -fsanitize=address,undefined)
add_executable(map_manager_tests test_map_manager.cpp ../../src/runtime/map_manager.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp
    ../../src/engine/assets/scene_file.cpp)
target_include_directories(map_manager_tests PRIVATE ../../src)
target_compile_options(map_manager_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(map_manager_tests PRIVATE -fsanitize=address,undefined)
add_executable(player_session_tests test_player_session.cpp ../../src/gameplay/character/character_controller.cpp)
target_include_directories(player_session_tests PRIVATE ../../src)
target_compile_options(player_session_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(player_session_tests PRIVATE -fsanitize=address,undefined)
add_executable(crow_nest_tests test_crow_nest.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp
    ../../src/engine/anim/character.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(crow_nest_tests PRIVATE ../../src)
target_compile_options(crow_nest_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(crow_nest_tests PRIVATE -fsanitize=address,undefined)
add_executable(crow_route_tests test_crow_route.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp ../../src/engine/nav/navmesh.cpp)
target_include_directories(crow_route_tests PRIVATE ../../src)
target_compile_options(crow_route_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(crow_route_tests PRIVATE -fsanitize=address,undefined)
add_executable(crow_world_tests test_crow_world.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/engine/anim/character.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp)
target_include_directories(crow_world_tests PRIVATE ../../src)
target_compile_options(crow_world_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(crow_world_tests PRIVATE -fsanitize=address,undefined)
add_executable(firelink_tests test_firelink.cpp ../../src/gameplay/progression/asylum_events.cpp ../../src/gameplay/progression/progression_state.cpp
    ../../src/gameplay/progression/oscar_dialogue.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(firelink_tests PRIVATE ../../src)
target_compile_options(firelink_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(firelink_tests PRIVATE -fsanitize=address,undefined)
add_executable(firelink_spatial_tests test_firelink_spatial.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/engine/nav/navmesh.cpp ../../src/engine/nav/nav_query.cpp)
target_include_directories(firelink_spatial_tests PRIVATE ../../src)
target_compile_options(firelink_spatial_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(firelink_spatial_tests PRIVATE -fsanitize=address,undefined)
add_executable(firelink_fall_tests test_firelink_falls.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/gameplay/character/character_controller.cpp)
target_include_directories(firelink_fall_tests PRIVATE ../../src)
target_compile_options(firelink_fall_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(firelink_fall_tests PRIVATE -fsanitize=address,undefined)

add_executable(firelink_locomotion_tests test_firelink_locomotion.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/engine/nav/navmesh.cpp ../../src/engine/nav/nav_query.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/gameplay/character/character_controller.cpp)
target_include_directories(firelink_locomotion_tests PRIVATE ../../src)
target_compile_options(firelink_locomotion_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(firelink_locomotion_tests PRIVATE -fsanitize=address,undefined)

add_executable(firelink_camera_tests test_firelink_camera.cpp ../../src/gameplay/camera/third_person_camera.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp)
target_include_directories(firelink_camera_tests PRIVATE ../../src)
target_compile_options(firelink_camera_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(firelink_camera_tests PRIVATE -fsanitize=address,undefined)

add_executable(burg_tests test_burg.cpp ../../src/gameplay/ai/hollow_ai_navigation.cpp ../../src/gameplay/character/player_items.cpp ../../src/gameplay/character/player_magic.cpp ../../src/gameplay/progression/player_effects.cpp ../../src/engine/anim/character.cpp ../../src/engine/nav/agent_motion.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/engine/nav/navmesh.cpp ../../src/engine/nav/nav_query.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/gameplay/camera/third_person_camera.cpp)
target_include_directories(burg_tests PRIVATE ../../src)
target_compile_options(burg_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(burg_tests PRIVATE -fsanitize=address,undefined)

get_target_property(BURG_TREASURE_SOURCES burg_tests SOURCES)
list(REMOVE_ITEM BURG_TREASURE_SOURCES test_burg.cpp)
add_executable(burg_treasure_tests test_burg_treasure.cpp ${BURG_TREASURE_SOURCES})
target_include_directories(burg_treasure_tests PRIVATE ../../src)
target_compile_options(burg_treasure_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(burg_treasure_tests PRIVATE -fsanitize=address,undefined)

add_executable(burg_recovery_tests test_burg_recovery.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp
    ../../src/gameplay/character/player_items.cpp ../../src/gameplay/character/player_magic.cpp ../../src/gameplay/progression/player_effects.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/gameplay/core/world_collision.cpp)
target_include_directories(burg_recovery_tests PRIVATE ../../src)
target_compile_options(burg_recovery_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(burg_recovery_tests PRIVATE -fsanitize=address,undefined)

# Actual runtime polling + player translation, with platform service stand-ins only.
add_executable(runtime_input_tests test_runtime_input.cpp runtime_input_platform.cpp
    ../../src/runtime/runtime_input.cpp ../../src/runtime/runtime_player_input.cpp
    ../../src/runtime/game_runtime.cpp ../../src/runtime/runtime_development_input.cpp
    ../../src/gameplay/character/character_controller.cpp ../../src/gameplay/character/player_items.cpp ../../src/gameplay/character/player_magic.cpp ../../src/gameplay/progression/player_effects.cpp
    ../../src/gameplay/camera/third_person_camera.cpp ../../src/gameplay/camera/target_lock.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp ../../src/gameplay/events/talk_script.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/engine/nav/navmesh.cpp ../../src/engine/anim/character.cpp
    ../../src/engine/anim/animation.cpp ../../src/engine/anim/pose.cpp
    ../../src/engine/anim/composite_character.cpp ../../src/runtime/weapon_pack_residency.cpp
    # the System page's graphics options map onto PicaScale profiles and names
    ../../src/engine/renderer/picascale/picascale_config.cpp)
target_include_directories(runtime_input_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(runtime_input_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(runtime_input_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(runtime_input_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
find_package(Threads REQUIRED)
target_link_libraries(runtime_input_tests PRIVATE Threads::Threads)

target_sources(runtime_input_tests PRIVATE
    ../../src/app/input_devices.cpp
    ../../src/gameplay/camera/adjacent_camera_collision.cpp
    ../../src/runtime/runtime_view.cpp
    ../../src/engine/audio/audio_system.cpp
    ../../src/engine/audio/ambience_system.cpp
    ../../src/engine/audio/sound_places.cpp
    ../../src/engine/scene/scene.cpp
    ../../src/engine/scene/character_world.cpp
    ../../src/engine/scene/door_system.cpp
    ../../src/engine/combat/combat_world.cpp
    ../../src/engine/combat/boss_actor.cpp
    ../../src/engine/combat/character_volumes.cpp
    ../../src/engine/camera/camera.cpp
    ../../src/engine/camera/free_camera.cpp
    ../../src/engine/nav/nav_query.cpp
    ../../src/gameplay/core/gameplay_trace.cpp
    ../../src/engine/platform/async_writer.cpp
    ../../src/engine/platform/async_writer_3ds.cpp
    ../../src/engine/profiling/profiler.cpp
    ../../src/gameplay/progression/save_worker_3ds.cpp
    ../../src/gameplay/progression/save_queue.cpp
    ../../src/gameplay/progression/save_location.cpp
    ../../src/gameplay/progression/oscar_controller.cpp
    ../../src/gameplay/progression/oscar_dialogue.cpp
    ../../src/gameplay/boss/asylum_demon_controller.cpp
    ../../src/gameplay/cutscene/crow_transfer.cpp
    ../../src/gameplay/cutscene/story_scene.cpp
    ../../src/gameplay/cutscene/remo_actor_playback.cpp
    ../../src/gameplay/cutscene/cutscene_controller.cpp
    ../../src/gameplay/cutscene/cutscene_camera_diagnostic.cpp
    ../../src/gameplay/cutscene/cutscene_sound_playback.cpp
    ../../src/runtime/runtime_crow_transfer.cpp
    ../../src/runtime/runtime_guide_items.cpp
    ../../src/runtime/runtime_cinematic_video.cpp
    ../../src/gameplay/cutscene/cinematic_video.cpp
    cinematic_video_player_host.cpp
    ../../src/ui/ui_system.cpp
    ../../src/ui/ui_draw_list.cpp
    ../../src/ui/ui_input.cpp
    ../../src/ui/ui_icons.cpp
    ../../src/ui/ui_view_common.cpp
    ../../src/ui/inventory_view.cpp
    ../../src/ui/status_view.cpp
    ../../src/ui/equipment_view.cpp
    ../../src/ui/hud_view.cpp
    ../../src/ui/dashboard_view.cpp
    ../../src/ui/ui_original_views.cpp
    ../../src/ui/ui_catalog.cpp
    ../../src/ui/ui_gameplay_adapter.cpp
    ../../src/ui/ui_skin.cpp
    # MapSession::Breakables (by value in GameRuntime): system, piles, debris cache with the host port.
    ../../src/gameplay/props/breakable_system.cpp
    ../../src/gameplay/props/debris_pool.cpp
    ../../src/engine/assets/breakable_file.cpp
    ../../src/runtime/breakable_debris_cache.cpp
    breakable_debris_port_host.cpp
    # MapSession::gargoyle_sounds (Bell Gargoyle overlay bank) with the host port.
    ../../src/runtime/gargoyle_sound_bank.cpp
    gargoyle_sound_port_host.cpp
)

# M7.5 focused diagnosis: reuse the actual polling/player translation units and
# existing platform boundary. This static fixture is not NPC/world acceptance.
get_target_property(BURG_RUNTIME_INPUT_SOURCES runtime_input_tests SOURCES)
list(REMOVE_ITEM BURG_RUNTIME_INPUT_SOURCES test_runtime_input.cpp)
add_executable(burg_world_input_tests test_burg_world_input.cpp ${BURG_RUNTIME_INPUT_SOURCES})
target_include_directories(burg_world_input_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(burg_world_input_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(burg_world_input_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(burg_world_input_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(burg_world_input_tests PRIVATE Threads::Threads)

add_executable(fall_damage_runtime_tests test_fall_damage_runtime.cpp ${BURG_RUNTIME_INPUT_SOURCES})
target_include_directories(fall_damage_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(fall_damage_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(fall_damage_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(fall_damage_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(fall_damage_runtime_tests PRIVATE Threads::Threads)

# M7.5 complete CPU runtime owners. Only GPU/audio/physical services have stand-ins.
enable_language(C)
add_subdirectory(../../third_party/lua50 lua50)
get_target_property(BURG_INTEGRATED_SOURCES runtime_input_tests SOURCES)
list(REMOVE_ITEM BURG_INTEGRATED_SOURCES test_runtime_input.cpp runtime_input_platform.cpp)
file(GLOB_RECURSE BURG_GAMEPLAY_SOURCES CONFIGURE_DEPENDS ../../src/gameplay/*.cpp)
list(APPEND BURG_INTEGRATED_SOURCES ${BURG_GAMEPLAY_SOURCES})
set(BURG_RUNTIME_CPU map_loading runtime_actor_startup runtime_player_startup runtime_view runtime_combat
    runtime_interactions runtime_player runtime_progression runtime_shutdown map_session map_manager
    actor_lifecycle actor_residency source_boss helpers people_actions actor_animation strike_feed actor_combat player_critical actor_helpers actor_fall actor_revival hollow_integration asylum_integration weapon_pack_gpu weapon_rig
    runtime_diagnostics runtime_breakables maps/map_module_registry maps/asylum_module maps/burg_module maps/parish_gate maps/bell_gargoyles maps/parish_bell
    maps/firelink_module maps/firelink_lift maps/merchant_interaction
    maps/scripted_module maps/scripted_map maps/scripted_traps maps/talk_module npc_talk)
foreach(unit IN LISTS BURG_RUNTIME_CPU)
    list(APPEND BURG_INTEGRATED_SOURCES ../../src/runtime/${unit}.cpp)
endforeach()
list(APPEND BURG_INTEGRATED_SOURCES ../../src/engine/nav/ladders.cpp ../../src/engine/nav/agent_motion.cpp
    ../../src/lighting/lighting_system.cpp ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp
    ../../src/engine/renderer/fog_curve.cpp ../../src/visuals/fog_gate.cpp ../../src/visuals/strike_effects_file.cpp
    ../../src/examples/character_demo.cpp ../../src/examples/navigation_demo.cpp ../../src/examples/integration_demo.cpp)
list(REMOVE_DUPLICATES BURG_INTEGRATED_SOURCES)
add_executable(merchant_ui_tests test_merchant_ui.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(merchant_ui_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(merchant_ui_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(merchant_ui_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(merchant_ui_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(merchant_ui_tests PRIVATE Threads::Threads ds_lua50)
add_executable(burg_integrated_tests test_burg_integrated.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(burg_integrated_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(burg_integrated_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(burg_integrated_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(burg_integrated_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(burg_integrated_tests PRIVATE Threads::Threads ds_lua50)

add_executable(owner_playtest_tests test_owner_playtest.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(owner_playtest_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(owner_playtest_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(owner_playtest_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(owner_playtest_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(owner_playtest_tests PRIVATE Threads::Threads ds_lua50)

add_executable(gameplay_effect_tests test_gameplay_effects.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(gameplay_effect_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(gameplay_effect_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(gameplay_effect_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(gameplay_effect_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(gameplay_effect_tests PRIVATE Threads::Threads ds_lua50)

add_executable(taurus_fog_runtime_tests test_taurus_fog_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(taurus_fog_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(taurus_fog_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(taurus_fog_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(taurus_fog_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(taurus_fog_runtime_tests PRIVATE Threads::Threads ds_lua50)

# The fog-wall walk over single steps up and down, on collision built in memory.
add_executable(grounded_passage_tests test_grounded_passage.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp)
target_include_directories(grounded_passage_tests PRIVATE ../../src)
target_compile_options(grounded_passage_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(grounded_passage_tests PRIVATE -fsanitize=address,undefined)
add_executable(line_action_tests test_line_action.cpp)
target_include_directories(line_action_tests PRIVATE ../../src)
target_compile_options(line_action_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(line_action_tests PRIVATE -fsanitize=address,undefined)

add_executable(lock_switch_runtime_tests test_lock_switch_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(lock_switch_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(lock_switch_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(lock_switch_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(lock_switch_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(lock_switch_runtime_tests PRIVATE Threads::Threads ds_lua50)

add_executable(crossbow_runtime_tests test_crossbow_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(crossbow_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(crossbow_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(crossbow_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(crossbow_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(crossbow_runtime_tests PRIVATE Threads::Threads ds_lua50)

add_executable(burg_residency_tests test_burg_residency.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(burg_residency_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(burg_residency_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(burg_residency_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(burg_residency_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(burg_residency_tests PRIVATE Threads::Threads ds_lua50)

# A waking model's vertices on a linear heap that breaks up (upper Burg and Depths bundles).
add_executable(residency_vertices_tests test_residency_vertices.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(residency_vertices_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(residency_vertices_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(residency_vertices_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(residency_vertices_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(residency_vertices_tests PRIVATE Threads::Threads ds_lua50)

# The same with a thread that reads the wakes, as on the console.
add_executable(residency_wake_thread_tests test_residency_vertices.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(residency_wake_thread_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(residency_wake_thread_tests PRIVATE DS_RUNTIME_INPUT_HOST=1 DS_WAKE_WORKER_HOST_THREAD=1)
target_compile_options(residency_wake_thread_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(residency_wake_thread_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(residency_wake_thread_tests PRIVATE Threads::Threads ds_lua50)

add_executable(player_status_runtime_tests test_player_status_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(player_status_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(player_status_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(player_status_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(player_status_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(player_status_runtime_tests PRIVATE Threads::Threads ds_lua50)
# Drake Sword: actual HID stance chord, two-handed R2 a58_4300 and its Bullet 1000 chain on Burg.
add_executable(drake_sword_runtime_tests test_drake_sword_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(drake_sword_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(drake_sword_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(drake_sword_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(drake_sword_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(drake_sword_runtime_tests PRIVATE Threads::Threads ds_lua50)
add_executable(weapon_pack_runtime_tests test_weapon_pack_runtime.cpp runtime_burg_platform.cpp
    ../../src/runtime/runtime_ui.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(weapon_pack_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(weapon_pack_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(weapon_pack_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(weapon_pack_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(weapon_pack_runtime_tests PRIVATE Threads::Threads ds_lua50)
add_executable(homeward_runtime_tests test_homeward_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES}
    ../../src/runtime/runtime_session_setup.cpp)
target_include_directories(homeward_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(homeward_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(homeward_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(homeward_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(homeward_runtime_tests PRIVATE Threads::Threads ds_lua50)
add_executable(weapon_coating_runtime_tests test_weapon_coating_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(weapon_coating_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(weapon_coating_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(weapon_coating_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(weapon_coating_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(weapon_coating_runtime_tests PRIVATE Threads::Threads ds_lua50)

add_executable(asylum_return_runtime_tests test_asylum_return_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(asylum_return_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(asylum_return_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(asylum_return_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(asylum_return_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(asylum_return_runtime_tests PRIVATE Threads::Threads ds_lua50)

add_executable(fog_barrier_tests test_fog_barriers.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp)
target_include_directories(fog_barrier_tests PRIVATE ../../src)
target_compile_options(fog_barrier_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(fog_barrier_tests PRIVATE -fsanitize=address,undefined -Wl,--wrap=malloc,--wrap=calloc)

add_executable(player_critical_tests test_player_critical.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(player_critical_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(player_critical_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(player_critical_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -ffunction-sections -fdata-sections -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(player_critical_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(player_critical_tests PRIVATE Threads::Threads ds_lua50)

add_executable(gameapp_burg_tests test_burg_integrated.cpp runtime_burg_platform.cpp runtime_gameapp_platform.cpp
    ../../src/app/game_app.cpp ../../src/app/app_config.cpp ../../src/app/app_log.cpp
    ../../src/engine/renderer/picascale/picascale_config.cpp
    ../../src/runtime/runtime_startup.cpp ../../src/runtime/runtime_lighting.cpp
    ../../src/runtime/runtime_cinematic.cpp ../../src/runtime/runtime_map_audio.cpp
    ../../src/runtime/runtime_session_setup.cpp ../../src/runtime/runtime_preload.cpp
    ../../src/runtime/runtime_map_demos.cpp
    ../../src/runtime/persistent_session.cpp
    ../../src/engine/profiling/spatial_benchmark.cpp ../../src/engine/renderer/fog_curve.cpp
    ${BURG_INTEGRATED_SOURCES})
target_include_directories(gameapp_burg_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(gameapp_burg_tests PRIVATE DS_RUNTIME_INPUT_HOST=1 DS_GAMEAPP_STARTUP_HOST=1)
target_compile_options(gameapp_burg_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(gameapp_burg_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(gameapp_burg_tests PRIVATE Threads::Threads ds_lua50)
# Keep line tables in this large integration harness; all linked runtime units
# retain full debug information and ASan/UBSan. This bounds iterative test-build
# memory/time without changing numeric optimization or runtime behavior.
set_source_files_properties(test_burg_integrated.cpp PROPERTIES COMPILE_OPTIONS "-g1")

add_executable(taurus_tower_input_tests test_taurus_tower_input.cpp)
target_include_directories(taurus_tower_input_tests PRIVATE ../../src)
target_compile_options(taurus_tower_input_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(taurus_tower_input_tests PRIVATE -fsanitize=address,undefined)

# Read-only audit of initial/victory/rest saves produced by the actual HID run.
add_executable(taurus_victory_save_tests test_taurus_victory_save.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp)
target_include_directories(taurus_victory_save_tests PRIVATE ../../src)
target_compile_options(taurus_victory_save_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(taurus_victory_save_tests PRIVATE -fsanitize=address,undefined)

add_executable(taurus_victory_input_tests test_taurus_victory_input.cpp)
target_include_directories(taurus_victory_input_tests PRIVATE ../../src)
target_compile_options(taurus_victory_input_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(taurus_victory_input_tests PRIVATE -fsanitize=address,undefined)

add_executable(player_context_tests test_player_context.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(player_context_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(player_context_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(player_context_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -ffunction-sections -fdata-sections -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(player_context_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(player_context_tests PRIVATE Threads::Threads ds_lua50)

# Same production GameApp/config boundary as the native entry point; the old
# context fixture deliberately bypasses it and cannot catch placement guards.
get_target_property(MOVESET_GAMEAPP_SOURCES gameapp_burg_tests SOURCES)
list(REMOVE_ITEM MOVESET_GAMEAPP_SOURCES test_burg_integrated.cpp)
add_executable(gameapp_moveset_tests test_player_context.cpp ${MOVESET_GAMEAPP_SOURCES})
target_include_directories(gameapp_moveset_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(gameapp_moveset_tests PRIVATE DS_RUNTIME_INPUT_HOST=1 DS_GAMEAPP_STARTUP_HOST=1)
target_compile_options(gameapp_moveset_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -ffunction-sections -fdata-sections -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(gameapp_moveset_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(gameapp_moveset_tests PRIVATE Threads::Threads ds_lua50)
add_executable(moveset_save_fixture make_moveset_save.cpp ../../src/gameplay/progression/progression_state.cpp)
target_include_directories(moveset_save_fixture PRIVATE ../../src)
target_compile_options(moveset_save_fixture PRIVATE -O1 -g -ffunction-sections -fdata-sections -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(moveset_save_fixture PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)

add_executable(player_moveset_tests test_player_moveset.cpp)
target_include_directories(player_moveset_tests PRIVATE ../../src)
target_compile_options(player_moveset_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(player_moveset_tests PRIVATE -fsanitize=address,undefined)

add_executable(equipment_save_fixture make_equipment_save.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp)
target_include_directories(equipment_save_fixture PRIVATE ../../src)
target_compile_options(equipment_save_fixture PRIVATE -Wall -Wextra -O1 -g -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(equipment_save_fixture PRIVATE -fsanitize=address,undefined)

# Read-only source attack observations drive ordinary queued B; no gameplay APIs.
add_executable(roll_contact_input_tests test_roll_contact_input.cpp)
target_include_directories(roll_contact_input_tests PRIVATE ../../src)
target_compile_options(roll_contact_input_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(roll_contact_input_tests PRIVATE -fsanitize=address,undefined)

add_executable(contact_witness_tests test_contact_witness.cpp ../../src/engine/combat/combat_world.cpp)
target_include_directories(contact_witness_tests PRIVATE ../../src)
target_compile_options(contact_witness_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(contact_witness_tests PRIVATE -fsanitize=address,undefined)

add_executable(linear_allocation_envelope_tests test_linear_allocation_envelope.cpp
    ../../src/engine/platform/linear_memory_observer_3ds.cpp)
target_include_directories(linear_allocation_envelope_tests PRIVATE mock_linear_observer ../../src)
target_compile_definitions(linear_allocation_envelope_tests PRIVATE DS_LINEAR_OBSERVER=1)
target_compile_options(linear_allocation_envelope_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(linear_allocation_envelope_tests PRIVATE -fsanitize=address,undefined)

# Exact segmented CPU key owner: distinct malloc/linear allocation failures.
add_executable(segmented_key_owner_tests test_segmented_key_owner.cpp
    ../../src/engine/anim/character.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(segmented_key_owner_tests PRIVATE fake_3ds ../../src)
target_compile_options(segmented_key_owner_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(segmented_key_owner_tests PRIVATE -fsanitize=address,undefined
    -Wl,--wrap=malloc,--wrap=free,--wrap=posix_memalign)

add_executable(merchant_seam_tests test_merchant_seam.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/gameplay/character/character_controller.cpp)
target_include_directories(merchant_seam_tests PRIVATE ../../src)
target_compile_options(merchant_seam_tests PRIVATE -O1 -g -UNDEBUG -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(merchant_seam_tests PRIVATE -fsanitize=address,undefined)

# Actual asynchronous save worker + production codec, with slow/failing writes
# only in the HOST link wrapper. No game transaction or runtime state injection.
add_executable(save_shutdown_tests test_save_shutdown.cpp
    ../../src/gameplay/progression/save_worker_3ds.cpp ../../src/gameplay/progression/save_queue.cpp
    ../../src/gameplay/progression/progression_state.cpp ../../src/gameplay/progression/asylum_events.cpp
    ../../src/engine/assets/scene_file.cpp)
target_include_directories(save_shutdown_tests PRIVATE ../engine/fake_3ds ../../src)
target_compile_options(save_shutdown_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(save_shutdown_tests PRIVATE -fsanitize=address,undefined -Wl,--wrap=write)
target_link_libraries(save_shutdown_tests PRIVATE Threads::Threads)

add_executable(merchant_camera_tests test_merchant_camera.cpp
    ../../src/gameplay/camera/adjacent_camera_collision.cpp ../../src/gameplay/camera/third_person_camera.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/runtime/map_manager.cpp)
target_include_directories(merchant_camera_tests PRIVATE ../../src)
target_compile_options(merchant_camera_tests PRIVATE -O1 -g -UNDEBUG -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(merchant_camera_tests PRIVATE -fsanitize=address,undefined -Wl,--wrap=malloc -Wl,--wrap=calloc)

# Hellkite ground/tail/death path only; CPU production integration and original Lua.
add_executable(hellkite_battle_tests test_hellkite_battle.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(hellkite_battle_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(hellkite_battle_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(hellkite_battle_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(hellkite_battle_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(hellkite_battle_tests PRIVATE Threads::Threads ds_lua50)

add_executable(parish_gate_tests test_parish_gate.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/engine/anim/character.cpp ../../src/engine/anim/pose.cpp ../../src/engine/combat/combat_world.cpp
    ../../src/engine/nav/navmesh.cpp ../../src/engine/nav/nav_query.cpp ../../src/engine/nav/agent_motion.cpp)
target_include_directories(parish_gate_tests PRIVATE ../../src)
target_compile_options(parish_gate_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(parish_gate_tests PRIVATE -fsanitize=address,undefined)

add_executable(parish_gate_runtime_tests test_parish_gate_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(parish_gate_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(parish_gate_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(parish_gate_runtime_tests PRIVATE -O1 -g -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(parish_gate_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(parish_gate_runtime_tests PRIVATE Threads::Threads ds_lua50)

# Needs the lift overlay bundle (out/lift-20261210/bundle/DarkSouls3DS) as its argument.
add_executable(firelink_lift_runtime_tests test_firelink_lift_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(firelink_lift_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(firelink_lift_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(firelink_lift_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(firelink_lift_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(firelink_lift_runtime_tests PRIVATE Threads::Threads ds_lua50)

# Needs converted maps with events.dsq as its argument (see the test's header).
# One set of objects for every program that plays converted maps.
add_library(scripted_map_objects OBJECT runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES}
    ../../src/gameplay/progression/item_catalog.cpp ../../src/visuals/map_effects_file.cpp)
add_executable(scripted_map_runtime_tests test_scripted_map.cpp ../../src/runtime/runtime_session_setup.cpp $<TARGET_OBJECTS:scripted_map_objects>)
add_executable(fortress_runtime_tests test_fortress.cpp $<TARGET_OBJECTS:scripted_map_objects>)
add_executable(anor_londo_runtime_tests test_anor_londo.cpp $<TARGET_OBJECTS:scripted_map_objects>)
add_executable(spell_runtime_tests test_spells.cpp $<TARGET_OBJECTS:scripted_map_objects>)
add_executable(player_feel_runtime_tests test_player_feel.cpp $<TARGET_OBJECTS:scripted_map_objects>)
add_executable(player_feedback_runtime_tests test_player_feedback.cpp $<TARGET_OBJECTS:scripted_map_objects>)
add_executable(map_ways_tests test_map_ways.cpp $<TARGET_OBJECTS:scripted_map_objects>)
target_include_directories(scripted_map_objects PRIVATE $<TARGET_PROPERTY:ds_lua50,INTERFACE_INCLUDE_DIRECTORIES>)
foreach(program scripted_map_objects scripted_map_runtime_tests fortress_runtime_tests anor_londo_runtime_tests spell_runtime_tests player_feel_runtime_tests player_feedback_runtime_tests map_ways_tests)
    target_include_directories(${program} PRIVATE fake_3ds ../../src)
    target_compile_definitions(${program} PRIVATE DS_RUNTIME_INPUT_HOST=1)
    target_compile_options(${program} PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
        -ffunction-sections -fdata-sections -fsanitize=address,undefined
        -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
endforeach()
foreach(program scripted_map_runtime_tests fortress_runtime_tests anor_londo_runtime_tests spell_runtime_tests player_feel_runtime_tests player_feedback_runtime_tests map_ways_tests)
    target_link_options(${program} PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
    target_link_libraries(${program} PRIVATE Threads::Threads ds_lua50)
endforeach()

add_executable(bell_gargoyle_runtime_tests test_bell_gargoyle_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(bell_gargoyle_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(bell_gargoyle_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(bell_gargoyle_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(bell_gargoyle_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(bell_gargoyle_runtime_tests PRIVATE Threads::Threads ds_lua50)

# Debris model cache: selection, LRU, 256 KiB budget, pinning, block validation (host port stand-in).
add_executable(breakables_runtime_tests test_breakables_runtime.cpp breakable_debris_port_host.cpp
    ../../src/runtime/breakable_debris_cache.cpp
    ../../src/gameplay/props/breakable_system.cpp ../../src/gameplay/props/debris_pool.cpp
    ../../src/engine/assets/breakable_file.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/engine/anim/character.cpp ../../src/engine/anim/animation.cpp ../../src/engine/anim/pose.cpp)
target_include_directories(breakables_runtime_tests PRIVATE fake_3ds ../../src)
target_compile_options(breakables_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(breakables_runtime_tests PRIVATE -fsanitize=address,undefined)

# Breakable props in the complete CPU runtime (Burg): roll break, saved break on reload, camera probe.
# Needs a bundle with maps/m10_01_00_00/breakables.dbk; prints SKIP without one.
add_executable(breakables_world_tests test_breakables_world.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(breakables_world_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(breakables_world_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(breakables_world_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(breakables_world_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(breakables_world_tests PRIVATE Threads::Threads ds_lua50)
add_executable(firelink_lift_machine_tests test_firelink_lift_machine.cpp
    ../../src/gameplay/progression/firelink_lift.cpp)
target_include_directories(firelink_lift_machine_tests PRIVATE ../../src)
target_compile_options(firelink_lift_machine_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(firelink_lift_machine_tests PRIVATE -fsanitize=address,undefined)

# Bell Gargoyle sound bank residency (overlay near the Parish roof) against the host port stand-in.
add_executable(gargoyle_sound_bank_tests test_gargoyle_sound_bank.cpp gargoyle_sound_port_host.cpp
    ../../src/runtime/gargoyle_sound_bank.cpp
    ../../src/engine/audio/audio_system.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(gargoyle_sound_bank_tests PRIVATE fake_3ds ../../src)
target_compile_options(gargoyle_sound_bank_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(gargoyle_sound_bank_tests PRIVATE -fsanitize=address,undefined)
# Weapon class pack residency (stage 1 weapon system): synthetic DSA packs in a temporary directory.
add_executable(weapon_pack_residency_tests test_weapon_pack_residency.cpp
    ../../src/runtime/weapon_pack_residency.cpp ../../src/engine/anim/composite_character.cpp
    ../../src/engine/anim/character.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(weapon_pack_residency_tests PRIVATE fake_3ds ../../src)
target_compile_options(weapon_pack_residency_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(weapon_pack_residency_tests PRIVATE -fsanitize=address,undefined -Wl,--wrap=malloc)

# Roadmap M2-M4 HOST probes (tests/roadmap), explicit targets only: they need a converted bundle
# and are not part of scripts/run_tests.sh. Assertions stay active in every probe.
add_executable(roadmap_scene_probe EXCLUDE_FROM_ALL ../roadmap/scene_probe.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/collision/collision_world.cpp
    ../../src/engine/collision/collision_query.cpp ../../src/gameplay/core/world_collision.cpp
    ../../src/gameplay/character/character_controller.cpp)
add_executable(roadmap_walk EXCLUDE_FROM_ALL ../roadmap/walk.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/collision/collision_world.cpp
    ../../src/engine/collision/collision_query.cpp ../../src/engine/nav/navmesh.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/gameplay/character/character_controller.cpp)
add_executable(roadmap_transitions EXCLUDE_FROM_ALL ../roadmap/transitions.cpp
    ../../src/runtime/map_manager.cpp ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/gameplay/character/character_controller.cpp)
add_executable(roadmap_encounter EXCLUDE_FROM_ALL ../roadmap/encounter.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/collision/collision_world.cpp
    ../../src/engine/collision/collision_query.cpp ../../src/engine/combat/boss_actor.cpp
    ../../src/engine/combat/combat_world.cpp ../../src/engine/combat/character_volumes.cpp
    ../../src/engine/anim/character.cpp ../../src/engine/anim/pose.cpp
    ../../src/engine/anim/animation.cpp ../../src/engine/scene/character_world.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/gameplay/character/character_controller.cpp
    ../../src/gameplay/boss/asylum_demon_controller.cpp ../../src/gameplay/boss/asylum_demon_runtime.cpp
    ../../src/gameplay/progression/asylum_events.cpp ../../src/gameplay/progression/progression_state.cpp
    ../../src/gameplay/progression/save_location.cpp)
set(ROADMAP_PROGRESSION ../../src/gameplay/progression)
add_executable(roadmap_guard EXCLUDE_FROM_ALL ../roadmap/save_guard.cpp
    ${ROADMAP_PROGRESSION}/save_location.cpp ${ROADMAP_PROGRESSION}/save_queue.cpp)
target_link_options(roadmap_guard PRIVATE -Wl,--wrap=write -Wl,--wrap=rename)
add_executable(roadmap_rpg EXCLUDE_FROM_ALL ../roadmap/rpg.cpp
    ${ROADMAP_PROGRESSION}/oscar_dialogue.cpp ${ROADMAP_PROGRESSION}/oscar_controller.cpp)
add_executable(roadmap_world EXCLUDE_FROM_ALL ../roadmap/world.cpp)
foreach(probe roadmap_guard roadmap_rpg roadmap_world)
    target_sources(${probe} PRIVATE ${ROADMAP_PROGRESSION}/progression_state.cpp
        ${ROADMAP_PROGRESSION}/asylum_events.cpp)
endforeach()
foreach(probe roadmap_scene_probe roadmap_walk roadmap_transitions roadmap_encounter roadmap_guard roadmap_rpg roadmap_world)
    target_include_directories(${probe} PRIVATE ../../src)
    target_compile_options(${probe} PRIVATE -UNDEBUG -O1 -g -Wall -Wextra -fno-fast-math
        -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
    target_link_options(${probe} PRIVATE -fsanitize=address,undefined)
endforeach()
# Two processes on one isolated save slot through the production GameApp/PersistentSession boundary.
add_executable(roadmap_route EXCLUDE_FROM_ALL ../roadmap/route.cpp ${MOVESET_GAMEAPP_SOURCES})
target_include_directories(roadmap_route PRIVATE fake_3ds ../../src)
target_compile_definitions(roadmap_route PRIVATE DS_RUNTIME_INPUT_HOST=1 DS_GAMEAPP_STARTUP_HOST=1)
target_compile_options(roadmap_route PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -ffunction-sections -fdata-sections
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(roadmap_route PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(roadmap_route PRIVATE Threads::Threads ds_lua50)

add_executable(map_tour_tests test_map_tour.cpp)
target_include_directories(map_tour_tests PRIVATE ../../src)
target_compile_options(map_tour_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(map_tour_tests PRIVATE -fsanitize=address,undefined)

add_executable(generic_map_tests test_generic_map.cpp ../../src/engine/assets/scene_file.cpp ../../src/visuals/fog_gate.cpp
    ../../src/engine/collision/collision_world.cpp)
target_include_directories(generic_map_tests PRIVATE ../../src)
target_compile_options(generic_map_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(generic_map_tests PRIVATE -fsanitize=address,undefined)

# Bonfires, respawn points and saves of every map; optional arguments are existing save files.
add_executable(world_state_tests test_world_state.cpp ${ROADMAP_PROGRESSION}/progression_state.cpp ${ROADMAP_PROGRESSION}/asylum_events.cpp
    ${ROADMAP_PROGRESSION}/map_encounters.cpp ../../src/gameplay/combat/people_source.cpp ../../src/gameplay/character/player_magic.cpp ../../src/engine/assets/scene_file.cpp ../../src/runtime/map_manager.cpp)
target_include_directories(world_state_tests PRIVATE ../../src)
target_compile_options(world_state_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG -ffunction-sections -fdata-sections
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(world_state_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)

# The enemies of a map without a hand-written module; optional arguments are converted map directories.
add_executable(map_encounter_tests test_map_encounters.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(map_encounter_tests PRIVATE fake_3ds ../../src)
target_compile_definitions(map_encounter_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(map_encounter_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(map_encounter_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(map_encounter_tests PRIVATE Threads::Threads ds_lua50)

# Walking between neighbouring maps; the optional argument is the maps folder of a converted bundle.
add_executable(map_seam_tests test_map_seams.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/engine/collision/collision_query.cpp
    ../../src/gameplay/core/world_collision.cpp ../../src/gameplay/character/character_controller.cpp)
target_include_directories(map_seam_tests PRIVATE ../../src)
target_compile_options(map_seam_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(map_seam_tests PRIVATE -fsanitize=address,undefined)

# The event interpreter; the optional argument is the maps folder of a converted bundle.
add_executable(event_vm_tests test_event_vm.cpp ../../src/gameplay/events/event_data.cpp
    ../../src/gameplay/events/event_vm.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(event_vm_tests PRIVATE ../../src)
target_compile_options(event_vm_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(event_vm_tests PRIVATE -fsanitize=address,undefined)

# The item catalogue and the lots it awards; the optional argument is the items folder of a converted bundle.
add_executable(item_catalog_tests test_item_catalog.cpp ${ROADMAP_PROGRESSION}/item_catalog.cpp ${ROADMAP_PROGRESSION}/progression_state.cpp
    ${ROADMAP_PROGRESSION}/asylum_events.cpp ../../src/engine/assets/scene_file.cpp ../../src/ui/ui_catalog.cpp)
target_include_directories(item_catalog_tests PRIVATE ../../src)
target_compile_options(item_catalog_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(item_catalog_tests PRIVATE -fsanitize=address,undefined)

# Ring of the Evil Eye: the death sweep over the runtime's actors (actor_combat.cpp).
add_executable(evil_eye_runtime_tests test_evil_eye_runtime.cpp runtime_burg_platform.cpp ${BURG_INTEGRATED_SOURCES})
target_include_directories(evil_eye_runtime_tests PRIVATE fake_3ds ../../src ../../src/runtime)
target_compile_definitions(evil_eye_runtime_tests PRIVATE DS_RUNTIME_INPUT_HOST=1)
target_compile_options(evil_eye_runtime_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -ffunction-sections -fdata-sections -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(evil_eye_runtime_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
target_link_libraries(evil_eye_runtime_tests PRIVATE Threads::Threads ds_lua50)
