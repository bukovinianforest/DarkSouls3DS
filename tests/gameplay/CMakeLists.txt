cmake_minimum_required(VERSION 3.13)
project(DarkSouls3DS_gameplay_tests CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_executable(actor_locomotion_tests test_actor_locomotion.cpp
    ${SRC}/engine/anim/animation.cpp ${SRC}/engine/anim/pose.cpp ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/nav/navmesh.cpp ${SRC}/engine/nav/agent_motion.cpp
    ${SRC}/engine/collision/collision_world.cpp ${SRC}/engine/collision/collision_query.cpp)
target_include_directories(actor_locomotion_tests PRIVATE ${SRC})
target_compile_options(actor_locomotion_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(actor_locomotion_tests PRIVATE -fsanitize=address,undefined)
add_executable(gameplay_tests test_gameplay.cpp
    ${SRC}/gameplay/progression/progression_state.cpp
    ${SRC}/gameplay/progression/save_location.cpp
    ${SRC}/gameplay/progression/save_queue.cpp
    ${SRC}/gameplay/progression/save_worker_3ds.cpp
    ${SRC}/gameplay/progression/asylum_events.cpp
    ${SRC}/gameplay/progression/oscar_controller.cpp
    ${SRC}/gameplay/progression/oscar_dialogue.cpp
    ${SRC}/gameplay/boss/asylum_demon_controller.cpp
    ${SRC}/gameplay/character/character_controller.cpp
    ${SRC}/gameplay/character/player_items.cpp ${SRC}/gameplay/character/player_magic.cpp ${SRC}/gameplay/progression/player_effects.cpp
    ${SRC}/gameplay/combat/npc_attack.cpp
    ${SRC}/gameplay/combat/projectiles.cpp
    ${SRC}/engine/combat/combat_world.cpp
    ${SRC}/gameplay/camera/third_person_camera.cpp
    ${SRC}/gameplay/camera/target_lock.cpp
    ${SRC}/gameplay/core/world_collision.cpp
    ${SRC}/gameplay/core/gameplay_trace.cpp
    ${SRC}/engine/platform/async_writer.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/nav/navmesh.cpp
    ${SRC}/engine/nav/ladders.cpp)
target_include_directories(gameplay_tests PRIVATE ${SRC})
set_source_files_properties(test_gameplay.cpp ${SRC}/gameplay/progression/save_worker_3ds.cpp
    PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/../engine/fake_3ds)
target_compile_options(gameplay_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(gameplay_tests PRIVATE -fsanitize=address,undefined)
find_package(Threads REQUIRED)
target_link_libraries(gameplay_tests PRIVATE Threads::Threads)

# Focused real-asset ranged regressions. Does not run a scripted acceptance route
# or depend on the unrelated, older full-route fixtures.
add_executable(ranged_gameplay_tests test_ranged.cpp
    ${SRC}/gameplay/character/character_controller.cpp
    ${SRC}/gameplay/character/player_items.cpp ${SRC}/gameplay/character/player_magic.cpp ${SRC}/gameplay/progression/player_effects.cpp
    ${SRC}/gameplay/combat/projectiles.cpp
    ${SRC}/gameplay/props/breakable_system.cpp  # player_melee.h: blade sweep against breakable props
    ${SRC}/gameplay/progression/progression_state.cpp
    ${SRC}/gameplay/progression/asylum_events.cpp
    ${SRC}/gameplay/core/world_collision.cpp
    ${SRC}/engine/combat/combat_world.cpp
    ${SRC}/engine/combat/character_volumes.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/anim/animation.cpp
    ${SRC}/engine/anim/pose.cpp ${SRC}/engine/anim/composite_character.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(ranged_gameplay_tests PRIVATE ${SRC})
target_compile_options(ranged_gameplay_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(ranged_gameplay_tests PRIVATE -fsanitize=address,undefined)

# Only precision-camera/body convergence and the resulting projectile path.
add_executable(projectile_aim_tests test_projectile_aim.cpp
    ${SRC}/gameplay/combat/projectiles.cpp ${SRC}/engine/combat/combat_world.cpp
    ${SRC}/engine/collision/collision_world.cpp ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(projectile_aim_tests PRIVATE ${SRC})
target_compile_options(projectile_aim_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(projectile_aim_tests PRIVATE -fsanitize=address,undefined)

# Volleys, homing and streams of enemies' bullets, by the game's own rows.
add_executable(volley_tests test_volleys.cpp
    ${SRC}/gameplay/combat/projectiles.cpp ${SRC}/engine/combat/combat_world.cpp ${SRC}/engine/combat/character_volumes.cpp
    ${SRC}/engine/anim/animation.cpp ${SRC}/engine/anim/pose.cpp ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/collision/collision_world.cpp ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(volley_tests PRIVATE ${SRC})
target_compile_options(volley_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(volley_tests PRIVATE -fsanitize=address,undefined)

get_target_property(LOADOUT_SOURCES ranged_gameplay_tests SOURCES)
list(REMOVE_ITEM LOADOUT_SOURCES test_ranged.cpp)
add_executable(loadout_tests test_loadout.cpp ${LOADOUT_SOURCES}
    ${SRC}/ui/ui_gameplay_adapter.cpp ${SRC}/ui/ui_system.cpp ${SRC}/ui/ui_catalog.cpp
    ${SRC}/ui/ui_draw_list.cpp ${SRC}/ui/ui_view_common.cpp ${SRC}/ui/equipment_view.cpp
    ${SRC}/ui/inventory_view.cpp ${SRC}/ui/status_view.cpp ${SRC}/ui/dashboard_view.cpp
    ${SRC}/ui/ui_original_views.cpp ${SRC}/ui/ui_skin.cpp ${SRC}/ui/ui_icons.cpp ${SRC}/ui/ui_input.cpp ${SRC}/ui/hud_view.cpp)
target_include_directories(loadout_tests PRIVATE ${SRC})
target_compile_options(loadout_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(loadout_tests PRIVATE -fsanitize=address,undefined)

get_target_property(ALPHA_ITEM_SOURCES loadout_tests SOURCES)
list(REMOVE_ITEM ALPHA_ITEM_SOURCES test_loadout.cpp)
add_executable(alpha_equipment_world_tests test_alpha_equipment_world.cpp ${ALPHA_ITEM_SOURCES})
target_include_directories(alpha_equipment_world_tests PRIVATE ${SRC})
target_compile_options(alpha_equipment_world_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(alpha_equipment_world_tests PRIVATE -fsanitize=address,undefined)

# Equipment/RPG transactions and UI previews only; no world-route driver.
get_target_property(RPG_SOURCES loadout_tests SOURCES)
list(REMOVE_ITEM RPG_SOURCES test_loadout.cpp)
add_executable(equipment_rpg_tests test_equipment_rpg.cpp ${RPG_SOURCES})
target_include_directories(equipment_rpg_tests PRIVATE ${SRC})
target_compile_options(equipment_rpg_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(equipment_rpg_tests PRIVATE -fsanitize=address,undefined)

add_executable(load_movement_tests test_load_movement.cpp ${RPG_SOURCES})
target_include_directories(load_movement_tests PRIVATE ${SRC})
target_compile_options(load_movement_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(load_movement_tests PRIVATE -fsanitize=address,undefined)

add_executable(source_locomotion_tests test_source_locomotion.cpp
    ${SRC}/gameplay/character/character_controller.cpp ${SRC}/gameplay/core/world_collision.cpp
    ${SRC}/engine/anim/character.cpp ${SRC}/engine/collision/collision_world.cpp ${SRC}/engine/collision/collision_query.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(source_locomotion_tests PRIVATE ${SRC})
target_compile_options(source_locomotion_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(source_locomotion_tests PRIVATE -fsanitize=address,undefined)

# Finite Firebomb action/contacts/selection/save cases, without route drivers.
add_executable(player_consumables_tests test_player_consumables.cpp ${RPG_SOURCES})
target_include_directories(player_consumables_tests PRIVATE ${SRC})
target_compile_options(player_consumables_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(player_consumables_tests PRIVATE -fsanitize=address,undefined)
# Workstream 5: resource restoration, ritual transactions and one-slot UI only.
add_executable(humanity_cycle_tests test_humanity_cycle.cpp ${RPG_SOURCES})
target_include_directories(humanity_cycle_tests PRIVATE ${SRC})
target_compile_options(humanity_cycle_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(humanity_cycle_tests PRIVATE -fsanitize=address,undefined)

add_executable(quick_items_tests test_quick_items.cpp ${RPG_SOURCES})
target_include_directories(quick_items_tests PRIVATE ${SRC})
target_compile_options(quick_items_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(quick_items_tests PRIVATE -fsanitize=address,undefined)
# Upgraded weapon and armor ids: options, costs, resolved rows, equip and save.
add_executable(equipment_upgrade_tests test_equipment_upgrade.cpp ${RPG_SOURCES})
target_include_directories(equipment_upgrade_tests PRIVATE ${SRC})
target_compile_options(equipment_upgrade_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(equipment_upgrade_tests PRIVATE -fsanitize=address,undefined)

# Focused armor/ring comparisons, source modifiers and unchanged save contract.
add_executable(armor_ring_tests test_armor_rings.cpp ${RPG_SOURCES})
target_include_directories(armor_ring_tests PRIVATE ${SRC})
target_compile_options(armor_ring_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(armor_ring_tests PRIVATE -fsanitize=address,undefined)

# Real predecessor saves and the combined quick-slot/equipment UI contract.
add_executable(quick_equipment_integration_tests test_quick_equipment_integration.cpp ${RPG_SOURCES})
target_include_directories(quick_equipment_integration_tests PRIVATE ${SRC})
target_compile_options(quick_equipment_integration_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(quick_equipment_integration_tests PRIVATE -fsanitize=address,undefined)

add_executable(sacrifice_tests test_sacrifice.cpp ${RPG_SOURCES}
    ${SRC}/gameplay/progression/save_queue.cpp)
target_include_directories(sacrifice_tests PRIVATE ${SRC})
target_compile_options(sacrifice_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(sacrifice_tests PRIVATE -fsanitize=address,undefined)

add_executable(durability_tests test_durability.cpp ${RPG_SOURCES})
target_include_directories(durability_tests PRIVATE ${SRC})
target_compile_options(durability_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(durability_tests PRIVATE -fsanitize=address,undefined)

add_executable(trade_death_tests test_trade_death.cpp ${RPG_SOURCES})
target_include_directories(trade_death_tests PRIVATE ${SRC})
target_compile_options(trade_death_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(trade_death_tests PRIVATE -fsanitize=address,undefined)

add_executable(drake_sword_tests test_drake_sword.cpp ${RPG_SOURCES})
target_include_directories(drake_sword_tests PRIVATE ${SRC})
target_compile_options(drake_sword_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(drake_sword_tests PRIVATE -fsanitize=address,undefined)

add_executable(warrior_tests test_warrior.cpp ${RPG_SOURCES})
target_include_directories(warrior_tests PRIVATE ${SRC})
target_compile_options(warrior_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(warrior_tests PRIVATE -fsanitize=address,undefined)

# Breakable props: atkObj/defense rule, contacts, queue, oriented boxes, sweeps, no allocation after init.
add_executable(breakable_tests test_breakables.cpp
    ${SRC}/gameplay/props/breakable_system.cpp ${SRC}/gameplay/props/debris_pool.cpp
    ${SRC}/engine/assets/breakable_file.cpp ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/collision/collision_world.cpp ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/anim/character.cpp ${SRC}/engine/anim/animation.cpp ${SRC}/engine/anim/pose.cpp)
target_include_directories(breakable_tests PRIVATE ${SRC})
target_compile_options(breakable_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(breakable_tests PRIVATE -fsanitize=address,undefined -Wl,--wrap=malloc)

# Rider and camera carried with a moving vertical door part (lift platform).
add_executable(platform_carry_tests test_platform_carry.cpp
    ${SRC}/gameplay/character/character_controller.cpp
    ${SRC}/gameplay/camera/third_person_camera.cpp
    ${SRC}/gameplay/core/world_collision.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(platform_carry_tests PRIVATE ${SRC})
target_compile_options(platform_carry_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(platform_carry_tests PRIVATE -fsanitize=address,undefined)

# Bell Gargoyle fire breath: ring of growing bullets, spawn cadence, hit record, flame points.
add_executable(gargoyle_breath_tests test_gargoyle_breath.cpp ${SRC}/gameplay/boss/gargoyle_breath.cpp)
target_include_directories(gargoyle_breath_tests PRIVATE ${SRC})
target_compile_options(gargoyle_breath_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(gargoyle_breath_tests PRIVATE -fsanitize=address,undefined)

# Bell Gargoyle tail part (EMEVD 11015397): 65 HP on the partsHitMaskNo 1 volumes, body correction.
add_executable(gargoyle_tail_tests test_gargoyle_tail.cpp)
target_include_directories(gargoyle_tail_tests PRIVATE ${SRC})
target_compile_options(gargoyle_tail_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(gargoyle_tail_tests PRIVATE -fsanitize=address,undefined)

# Player spells: source tables, catalyst power, spell projectiles, attunement/uses/save, cast timeline.
add_executable(player_magic_tests test_player_magic.cpp ${SRC}/gameplay/ai/hollow_ai.cpp ${RPG_SOURCES})
target_include_directories(player_magic_tests PRIVATE ${SRC})
target_compile_options(player_magic_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(player_magic_tests PRIVATE -fsanitize=address,undefined)

# Talk scripts, a smith's lists and their windows; arguments: a scratch folder and, optional, a converted talk.dtk.
add_executable(npc_talk_tests test_npc_talk.cpp ${SRC}/runtime/npc_talk.cpp ${SRC}/gameplay/events/talk_script.cpp
    ${SRC}/gameplay/progression/item_catalog.cpp ${RPG_SOURCES})
target_include_directories(npc_talk_tests PRIVATE ${SRC})
target_compile_options(npc_talk_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(npc_talk_tests PRIVATE -fsanitize=address,undefined)

# Reactions to blows: clip by damage level and side, slide, throw, broken guard, ways to die, the weapon's bounce.
add_executable(hit_reaction_tests test_hit_reactions.cpp ${SRC}/gameplay/character/character_controller.cpp)
target_include_directories(hit_reaction_tests PRIVATE ${SRC})
target_compile_options(hit_reaction_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(hit_reaction_tests PRIVATE -fsanitize=address,undefined)

# Falls and landings by height, and the blend from clip to clip.
add_executable(player_feel_tests test_player_feel.cpp ${SRC}/gameplay/character/character_controller.cpp)
target_include_directories(player_feel_tests PRIVATE ${SRC})
target_compile_options(player_feel_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(player_feel_tests PRIVATE -fsanitize=address,undefined)
