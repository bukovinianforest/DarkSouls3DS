cmake_minimum_required(VERSION 3.13)
project(OriginalAiTests C CXX)
set(CMAKE_CXX_STANDARD 17)
add_compile_options(-O1 -g -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
add_link_options(-fsanitize=address,undefined)
add_subdirectory(../../third_party/lua50 lua50)
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_executable(bridge_combat_tests test_bridge_combat.cpp ${SRC}/gameplay/ai/original_ai.cpp
    ${SRC}/gameplay/ai/original_ai_data.cpp ${SRC}/gameplay/ai/original_hollow.cpp ${SRC}/gameplay/combat/people_source.cpp
    ${SRC}/gameplay/ai/hollow_ai.cpp ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/anim/character.cpp)
target_include_directories(bridge_combat_tests PRIVATE ${SRC})
target_link_libraries(bridge_combat_tests PRIVATE ds_lua50)
add_executable(crossbow_variant_tests test_crossbow_variant.cpp ${SRC}/gameplay/ai/original_ai.cpp
    ${SRC}/gameplay/ai/original_ai_data.cpp ${SRC}/gameplay/ai/original_hollow.cpp ${SRC}/gameplay/combat/people_source.cpp
    ${SRC}/gameplay/ai/hollow_ai.cpp ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/anim/character.cpp)
target_include_directories(crossbow_variant_tests PRIVATE ${SRC})
target_link_libraries(crossbow_variant_tests PRIVATE ds_lua50)
add_executable(original_ai_tests test_original_ai.cpp ${SRC}/engine/combat/combat_world.cpp ${SRC}/gameplay/ai/original_ai.cpp
    ${SRC}/gameplay/ai/original_ai_data.cpp
    ${SRC}/gameplay/ai/hollow_ai.cpp ${SRC}/gameplay/ai/original_hollow.cpp ${SRC}/gameplay/combat/people_source.cpp
    ${SRC}/gameplay/ai/original_boss.cpp ${SRC}/gameplay/boss/asylum_demon_controller.cpp
    ${SRC}/gameplay/combat/npc_attack.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(original_ai_tests PRIVATE ${SRC})
target_link_libraries(original_ai_tests PRIVATE ds_lua50)
add_executable(rc31_black_knight_tests test_rc31_black_knight.cpp
    ${SRC}/gameplay/ai/original_ai.cpp ${SRC}/gameplay/ai/original_ai_data.cpp
    ${SRC}/gameplay/ai/original_hollow.cpp ${SRC}/gameplay/combat/people_source.cpp ${SRC}/gameplay/ai/hollow_ai.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(rc31_black_knight_tests PRIVATE ${SRC})
target_link_libraries(rc31_black_knight_tests PRIVATE ds_lua50)
add_executable(bk_plan_retention_tests test_bk_plan_retention.cpp
    ${SRC}/gameplay/ai/original_ai.cpp ${SRC}/gameplay/ai/original_ai_data.cpp
    ${SRC}/gameplay/ai/original_hollow.cpp ${SRC}/gameplay/combat/people_source.cpp ${SRC}/gameplay/ai/hollow_ai.cpp
    ${SRC}/gameplay/ai/original_ai_world.cpp ${SRC}/gameplay/combat/npc_attack.cpp
    ${SRC}/gameplay/core/world_collision.cpp ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/collision/collision_world.cpp ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/nav/navmesh.cpp ${SRC}/engine/nav/nav_query.cpp ${SRC}/engine/nav/agent_motion.cpp
    ${SRC}/engine/anim/character.cpp ${SRC}/engine/anim/animation.cpp ${SRC}/engine/anim/pose.cpp
    ${SRC}/engine/combat/combat_world.cpp ${SRC}/engine/combat/character_volumes.cpp)
target_include_directories(bk_plan_retention_tests PRIVATE ${SRC})
target_link_libraries(bk_plan_retention_tests PRIVATE ds_lua50)
add_executable(original_ai_facing_tests test_attack_facing.cpp
    ${SRC}/gameplay/ai/original_ai.cpp ${SRC}/gameplay/ai/original_ai_data.cpp
    ${SRC}/gameplay/ai/original_hollow.cpp ${SRC}/gameplay/combat/people_source.cpp ${SRC}/gameplay/ai/hollow_ai.cpp
    ${SRC}/gameplay/combat/npc_attack.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(original_ai_facing_tests PRIVATE ${SRC})
target_link_libraries(original_ai_facing_tests PRIVATE ds_lua50)
add_executable(original_ai_audit audit_source.cpp ${SRC}/gameplay/ai/original_ai.cpp ${SRC}/gameplay/ai/original_ai_data.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(original_ai_audit PRIVATE ${SRC})
target_link_libraries(original_ai_audit PRIVATE ds_lua50)
add_executable(original_ai_data_tests test_source_data.cpp ${SRC}/gameplay/ai/original_ai.cpp
    ${SRC}/gameplay/ai/original_ai_data.cpp ${SRC}/gameplay/ai/original_hollow.cpp ${SRC}/gameplay/combat/people_source.cpp
    ${SRC}/gameplay/ai/hollow_ai.cpp ${SRC}/gameplay/ai/original_boss.cpp
    ${SRC}/gameplay/boss/asylum_demon_controller.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(original_ai_data_tests PRIVATE ${SRC})
target_link_libraries(original_ai_data_tests PRIVATE ds_lua50)
add_executable(original_ai_world_tests test_world_queries.cpp ${SRC}/gameplay/ai/original_ai_world.cpp
    ${SRC}/engine/nav/navmesh.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(original_ai_world_tests PRIVATE ${SRC})
add_executable(bonfire_lua_probe bonfire_lua_probe.cpp)
target_link_libraries(bonfire_lua_probe PRIVATE ds_lua50)
add_executable(combat_pressure_tests test_combat_pressure.cpp
    ${SRC}/gameplay/ai/original_boss.cpp ${SRC}/gameplay/boss/asylum_demon_controller.cpp
    ${SRC}/gameplay/ai/original_ai.cpp ${SRC}/gameplay/ai/original_ai_data.cpp
    ${SRC}/gameplay/ai/original_hollow.cpp ${SRC}/gameplay/combat/people_source.cpp ${SRC}/gameplay/ai/hollow_ai.cpp
    ${SRC}/gameplay/combat/npc_attack.cpp ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/anim/character.cpp)
target_include_directories(combat_pressure_tests PRIVATE ${SRC})
target_link_libraries(combat_pressure_tests PRIVATE ds_lua50)
add_executable(original_goal_lifetime_tests test_goal_lifetimes.cpp
    ${SRC}/gameplay/ai/original_ai.cpp ${SRC}/gameplay/ai/original_ai_data.cpp
    ${SRC}/gameplay/ai/original_hollow.cpp ${SRC}/gameplay/combat/people_source.cpp ${SRC}/gameplay/ai/hollow_ai.cpp
    ${SRC}/gameplay/ai/original_boss.cpp ${SRC}/gameplay/boss/asylum_demon_controller.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(original_goal_lifetime_tests PRIVATE ${SRC})
target_link_libraries(original_goal_lifetime_tests PRIVATE ds_lua50)
add_executable(burg_combat_tests test_burg_combat.cpp
    ${SRC}/gameplay/ai/original_ai.cpp ${SRC}/gameplay/ai/original_ai_data.cpp
    ${SRC}/gameplay/ai/original_hollow.cpp ${SRC}/gameplay/combat/people_source.cpp ${SRC}/gameplay/ai/hollow_ai.cpp
    ${SRC}/gameplay/combat/npc_attack.cpp ${SRC}/gameplay/character/character_controller.cpp
    ${SRC}/gameplay/progression/progression_state.cpp ${SRC}/gameplay/progression/asylum_events.cpp
    ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/anim/animation.cpp ${SRC}/engine/anim/pose.cpp
    ${SRC}/gameplay/combat/projectiles.cpp
    ${SRC}/engine/combat/combat_world.cpp ${SRC}/engine/combat/character_volumes.cpp
    ${SRC}/engine/collision/collision_world.cpp ${SRC}/engine/collision/collision_query.cpp)
target_include_directories(burg_combat_tests PRIVATE ${SRC})
target_link_libraries(burg_combat_tests PRIVATE ds_lua50)
add_executable(original_ai_reset_tests test_original_ai_reset.cpp
    ${SRC}/gameplay/ai/original_ai.cpp ${SRC}/gameplay/ai/original_ai_data.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(original_ai_reset_tests PRIVATE ${SRC})
target_link_libraries(original_ai_reset_tests PRIVATE ds_lua50)

add_executable(taurus_tests test_taurus.cpp ${SRC}/engine/nav/navmesh.cpp ${SRC}/engine/nav/ladders.cpp
    ${SRC}/gameplay/ai/original_boss.cpp ${SRC}/gameplay/ai/original_ai.cpp ${SRC}/gameplay/ai/original_ai_data.cpp
    ${SRC}/gameplay/boss/asylum_demon_controller.cpp ${SRC}/gameplay/character/character_controller.cpp
    ${SRC}/gameplay/progression/progression_state.cpp ${SRC}/gameplay/progression/asylum_events.cpp
    ${SRC}/gameplay/core/world_collision.cpp ${SRC}/engine/combat/boss_actor.cpp
    ${SRC}/engine/combat/combat_world.cpp ${SRC}/engine/combat/character_volumes.cpp
    ${SRC}/engine/anim/animation.cpp ${SRC}/engine/anim/character.cpp ${SRC}/engine/anim/pose.cpp
    ${SRC}/engine/scene/character_world.cpp ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/collision/collision_world.cpp ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/gameplay/props/breakable_system.cpp)  # player_melee.h: blade sweep against breakable props
target_include_directories(taurus_tests PRIVATE ${SRC})
target_link_libraries(taurus_tests PRIVATE ds_lua50)
get_target_property(BOSS_FALL_SOURCES taurus_tests SOURCES)
list(REMOVE_ITEM BOSS_FALL_SOURCES test_taurus.cpp)
add_executable(boss_fall_tests test_boss_fall.cpp ${BOSS_FALL_SOURCES})
target_include_directories(boss_fall_tests PRIVATE ${SRC})
target_link_libraries(boss_fall_tests PRIVATE ds_lua50)
add_executable(taurus_arena_probe taurus_arena_probe.cpp
    ${SRC}/engine/nav/navmesh.cpp ${SRC}/engine/nav/nav_query.cpp ${SRC}/engine/nav/ladders.cpp
    ${SRC}/engine/collision/collision_world.cpp ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/assets/scene_file.cpp ${SRC}/gameplay/core/world_collision.cpp
    ${SRC}/gameplay/character/character_controller.cpp)
target_include_directories(taurus_arena_probe PRIVATE ${SRC})
add_executable(taurus_fixture taurus_fixture.cpp ${SRC}/gameplay/progression/progression_state.cpp ${SRC}/gameplay/progression/asylum_events.cpp)
target_include_directories(taurus_fixture PRIVATE ${SRC})

get_target_property(FIRELINK_ENCOUNTER_SOURCES burg_combat_tests SOURCES)
list(REMOVE_ITEM FIRELINK_ENCOUNTER_SOURCES test_burg_combat.cpp)
add_executable(firelink_encounter_tests test_firelink_encounters.cpp ${FIRELINK_ENCOUNTER_SOURCES})
target_include_directories(firelink_encounter_tests PRIVATE ${SRC})
target_link_libraries(firelink_encounter_tests PRIVATE ds_lua50)

add_executable(optional_encounter_tests test_optional_encounters.cpp ${FIRELINK_ENCOUNTER_SOURCES})
target_include_directories(optional_encounter_tests PRIVATE ${SRC})
target_link_libraries(optional_encounter_tests PRIVATE ds_lua50)
add_executable(asylum_return_state_tests test_asylum_return_state.cpp
    ${SRC}/gameplay/progression/progression_state.cpp ${SRC}/gameplay/progression/asylum_events.cpp)
target_include_directories(asylum_return_state_tests PRIVATE ${SRC})
add_executable(parish_progression_tests test_parish_progression.cpp
    ${SRC}/gameplay/progression/progression_state.cpp ${SRC}/gameplay/progression/asylum_events.cpp
    ${SRC}/ui/ui_catalog.cpp)
target_include_directories(parish_progression_tests PRIVATE ${SRC})
target_compile_options(parish_progression_tests PRIVATE -UNDEBUG)

add_executable(humanoid_motion_tests test_humanoid_motions.cpp ${FIRELINK_ENCOUNTER_SOURCES})
target_include_directories(humanoid_motion_tests PRIVATE ${SRC})
target_link_libraries(humanoid_motion_tests PRIVATE ds_lua50)
get_target_property(OPTIONAL_ARENA_SOURCES taurus_arena_probe SOURCES)
list(REMOVE_ITEM OPTIONAL_ARENA_SOURCES taurus_arena_probe.cpp)
add_executable(optional_arena_probe optional_arena_probe.cpp ${OPTIONAL_ARENA_SOURCES})
target_include_directories(optional_arena_probe PRIVATE ${SRC})

# The existing Lua allocator supports these test-only macros. Keep its production
# sources/limits unchanged; inject a bounded normal-heap envelope in this target.
get_target_property(LUA50_PROBE_SOURCES ds_lua50 SOURCES)
add_library(ds_lua50_probe STATIC ${LUA50_PROBE_SOURCES})
target_include_directories(ds_lua50_probe PUBLIC ../../third_party/lua50/include PRIVATE ../../third_party/lua50/src)
target_compile_options(ds_lua50_probe PRIVATE -fno-fast-math -include ${CMAKE_CURRENT_SOURCE_DIR}/lua_allocator_probe.h)
target_compile_definitions(ds_lua50_probe PRIVATE l_realloc=ds_test_lua_realloc l_free=ds_test_lua_free)
target_link_libraries(ds_lua50_probe PUBLIC m)
add_executable(original_ai_memory_tests test_original_ai_memory.cpp
    ${SRC}/gameplay/ai/original_ai.cpp ${SRC}/gameplay/ai/original_ai_data.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(original_ai_memory_tests PRIVATE ${SRC})
target_link_libraries(original_ai_memory_tests PRIVATE ds_lua50_probe)

add_executable(burg_alley_tests test_burg_alley.cpp ${FIRELINK_ENCOUNTER_SOURCES}
    ${SRC}/engine/scene/door_system.cpp ${SRC}/engine/scene/character_world.cpp)
target_include_directories(burg_alley_tests PRIVATE ${SRC})
target_link_libraries(burg_alley_tests PRIVATE ds_lua50)

# Input-only acceptance of an actual Oscar victory save at the source bonfire.
add_executable(oscar_rest_input_tests test_oscar_rest_input.cpp)
target_include_directories(oscar_rest_input_tests PRIVATE ${SRC})
target_compile_options(oscar_rest_input_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(oscar_rest_input_tests PRIVATE -fsanitize=address,undefined)

add_executable(solaire_combat_tests test_solaire_combat.cpp ${FIRELINK_ENCOUNTER_SOURCES})
target_include_directories(solaire_combat_tests PRIVATE ${SRC})
target_link_libraries(solaire_combat_tests PRIVATE ds_lua50)


get_target_property(PARISH_CONTACT_SOURCES burg_combat_tests SOURCES)
list(REMOVE_ITEM PARISH_CONTACT_SOURCES test_burg_combat.cpp)
add_executable(parish_contact_tests test_parish_contacts.cpp ${PARISH_CONTACT_SOURCES})
target_include_directories(parish_contact_tests PRIVATE ${SRC})
target_link_libraries(parish_contact_tests PRIVATE ds_lua50)
add_executable(bell_gargoyle_tests test_bell_gargoyles.cpp ${BOSS_FALL_SOURCES})
target_include_directories(bell_gargoyle_tests PRIVATE ${SRC})
target_link_libraries(bell_gargoyle_tests PRIVATE ds_lua50)
