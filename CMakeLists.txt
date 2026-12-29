cmake_minimum_required(VERSION 3.13)
# Configure with the devkitPro toolchain (scripts/build.sh does this):
#   cmake -S . -B build/3ds -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/3DS.cmake
project(DarkSouls3DS CXX C)
add_subdirectory(third_party/lua50)

if(NOT NINTENDO_3DS)
    message(FATAL_ERROR "Configure with -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/3DS.cmake (host tests live in tests/engine)")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(APP_TITLE "Dark Souls 3DS")
set(APP_DESCRIPTION "Dark Souls 3DS")
set(APP_AUTHOR "DarkSouls3DS project")
set(DS_APP_ICON "${CTR_DEFAULT_ICON}" CACHE FILEPATH "HOME Menu icon PNG (owner-extracted original art stays local)")
option(DS_RENDER_DIAGNOSTICS "Compile optional renderer diagnostic overrides into the game" OFF)
# Empty: the production 30 MiB linear heap (src/main.cpp). The Azahar pre-render build sets it for its
# 96 MB app mode; never used for a console package.
set(DS_LINEAR_HEAP_MB "" CACHE STRING "Linear heap MiB of a pre-render build (empty: 30)")

set(DS_RUNTIME_SOURCES
    src/app/app_config.cpp
    src/app/app_log.cpp
    src/app/app_platform.cpp
    src/app/input_devices.cpp
    src/app/input_devices_3ds.cpp
    src/app/game_app.cpp
    src/runtime/actor_animation.cpp
    src/runtime/strike_feed.cpp
    src/runtime/actor_combat.cpp
    src/runtime/helpers.cpp
    src/runtime/player_critical.cpp
    src/runtime/actor_helpers.cpp
    src/runtime/actor_fall.cpp
    src/runtime/actor_revival.cpp
    src/runtime/actor_lifecycle.cpp
    src/runtime/actor_residency.cpp
    src/runtime/source_boss.cpp
    src/runtime/people_actions.cpp
    src/runtime/weapon_pack_residency.cpp
    src/runtime/weapon_pack_gpu.cpp
    src/runtime/weapon_rig.cpp
    src/runtime/asylum_integration.cpp
    src/runtime/game_runtime.cpp
    src/runtime/hollow_integration.cpp
    src/runtime/map_loading.cpp
    src/runtime/persistent_session.cpp
    src/runtime/map_manager.cpp
    src/runtime/map_session.cpp
    src/runtime/runtime_actor_startup.cpp
    src/runtime/runtime_audio.cpp
    src/runtime/runtime_cinematic.cpp
    src/runtime/runtime_crow_transfer.cpp
    src/runtime/runtime_guide_items.cpp
    src/runtime/runtime_cinematic_video.cpp
    src/runtime/cinematic_video_player_3ds.cpp
    src/runtime/breakable_debris_cache.cpp
    src/runtime/breakable_debris_port_3ds.cpp
    src/runtime/gargoyle_sound_bank.cpp
    src/runtime/gargoyle_sound_port_3ds.cpp
    src/runtime/runtime_combat.cpp
    src/runtime/runtime_breakables.cpp
    src/runtime/runtime_development_input.cpp
    src/runtime/runtime_diagnostics.cpp
    src/runtime/runtime_frame_diagnostics.cpp
    src/runtime/runtime_input.cpp
    src/runtime/runtime_interactions.cpp
    src/runtime/runtime_lighting.cpp
    src/runtime/runtime_map_audio.cpp
    src/runtime/runtime_map_demos.cpp
    src/runtime/runtime_player.cpp
    src/runtime/runtime_player_input.cpp
    src/runtime/runtime_player_startup.cpp
    src/runtime/runtime_preload.cpp
    src/runtime/runtime_progression.cpp
    src/runtime/runtime_render.cpp
    src/runtime/runtime_session_setup.cpp
    src/runtime/runtime_shutdown.cpp
    src/runtime/runtime_startup.cpp
    src/runtime/runtime_ui.cpp
    src/runtime/runtime_view.cpp
    src/runtime/maps/map_module_registry.cpp
    src/runtime/maps/asylum_module.cpp
    src/runtime/maps/burg_module.cpp
    src/runtime/maps/parish_gate.cpp
    src/runtime/maps/bell_gargoyles.cpp
    src/runtime/maps/parish_bell.cpp
    src/runtime/maps/firelink_module.cpp
    src/runtime/maps/firelink_lift.cpp
    src/runtime/maps/merchant_interaction.cpp
    src/runtime/maps/scripted_module.cpp
    src/runtime/maps/talk_module.cpp
    src/runtime/npc_talk.cpp
    src/runtime/maps/scripted_map.cpp
    src/runtime/maps/scripted_traps.cpp
)

add_executable(DarkSouls3DS
    src/main.cpp
    src/engine/platform/linear_memory_observer_3ds.cpp
    src/engine/platform/slot_reader_3ds.cpp
    src/engine/platform/task_thread_3ds.cpp
    src/engine/renderer/citro3d_queue_3ds.cpp
    src/engine/renderer/citro3d_uniforms_3ds.cpp
    src/engine/renderer/citro3d_fast_draw_3ds.cpp
    ${DS_RUNTIME_SOURCES}
    src/engine/anim/animation.cpp
    src/engine/anim/character.cpp
    src/engine/anim/composite_character.cpp
    src/engine/anim/pose.cpp
    src/engine/assets/breakable_file.cpp
    src/engine/assets/scene_file.cpp
    src/engine/audio/ambience_system.cpp
    src/engine/audio/sound_places.cpp
    src/engine/audio/audio_system.cpp
    src/engine/audio/sample_cache.cpp
    src/engine/camera/camera.cpp
    src/engine/camera/free_camera.cpp
    src/gameplay/camera/target_lock.cpp
    src/gameplay/camera/adjacent_camera_collision.cpp
    src/gameplay/camera/third_person_camera.cpp
    src/gameplay/cutscene/cutscene_controller.cpp
    src/gameplay/cutscene/cutscene_camera_diagnostic.cpp
    src/gameplay/cutscene/cutscene_sound_playback.cpp
    src/gameplay/cutscene/remo_actor_playback.cpp
    src/gameplay/cutscene/crow_transfer.cpp
    src/gameplay/cutscene/story_scene.cpp
    src/gameplay/cutscene/cinematic_video.cpp
    src/gameplay/props/breakable_system.cpp
    src/gameplay/props/debris_pool.cpp
    src/gameplay/progression/progression_state.cpp
    src/gameplay/progression/save_location.cpp
    src/gameplay/progression/save_queue.cpp
    src/gameplay/progression/save_worker_3ds.cpp
    src/gameplay/progression/asylum_events.cpp
    src/gameplay/progression/oscar_controller.cpp
    src/gameplay/progression/oscar_dialogue.cpp
    src/gameplay/progression/firelink_lift.cpp
    src/gameplay/progression/map_encounters.cpp
    src/gameplay/combat/people_source.cpp
    src/gameplay/progression/item_catalog.cpp
    src/gameplay/events/event_data.cpp
    src/gameplay/events/talk_script.cpp
    src/gameplay/events/event_vm.cpp
    src/gameplay/boss/asylum_demon_controller.cpp
    src/gameplay/boss/asylum_demon_runtime.cpp
    src/gameplay/boss/gargoyle_breath.cpp
    src/engine/collision/collision_query.cpp
    src/engine/combat/boss_actor.cpp
    src/engine/combat/character_volumes.cpp
    src/engine/combat/combat_world.cpp
    src/engine/collision/collision_world.cpp
    src/gameplay/character/character_controller.cpp
    src/gameplay/character/player_items.cpp
    src/gameplay/character/player_magic.cpp
    src/gameplay/progression/player_effects.cpp
    src/gameplay/combat/npc_attack.cpp
    src/gameplay/combat/projectiles.cpp
    src/gameplay/ai/hollow_ai.cpp
    src/gameplay/ai/original_ai.cpp
    src/gameplay/ai/original_ai_data.cpp
    src/gameplay/ai/original_ai_world.cpp
    src/gameplay/ai/original_hollow.cpp
    src/gameplay/ai/npc_action.cpp
    src/gameplay/ai/original_boss.cpp
    src/gameplay/ai/hollow_ai_navigation.cpp
    src/engine/nav/agent_motion.cpp
    src/gameplay/core/world_collision.cpp
    src/gameplay/core/gameplay_trace.cpp
    src/engine/platform/async_writer.cpp
    src/engine/platform/async_writer_3ds.cpp
    src/engine/platform/audio_3ds.cpp
    src/engine/platform/blob_reader_3ds.cpp
    src/engine/nav/ladders.cpp
    src/engine/nav/nav_query.cpp
    src/engine/nav/navmesh.cpp
    src/engine/profiling/profiler.cpp
    src/engine/profiling/spatial_benchmark.cpp
    src/engine/profiling/sd_write_benchmark_3ds.cpp
    src/engine/renderer/renderer.cpp
    src/engine/renderer/screen_dither_3ds.cpp
    src/engine/renderer/picascale/picascale_3ds.cpp
    src/engine/renderer/picascale/picascale_config.cpp
    src/engine/renderer/picascale/dynamic_resolution.cpp
    src/visuals/water_file.cpp
    src/visuals/map_effects_file.cpp
    src/visuals/map_effects.cpp
    src/visuals/strike_effects_file.cpp
    src/visuals/strike_visuals.cpp
    src/visuals/surface_effects.cpp
    src/visuals/bomb_visuals.cpp
    src/visuals/bomb_fx_file.cpp
    src/visuals/fog_gate.cpp
    src/visuals/fog_gate_visuals.cpp
    src/visuals/treasure_visuals.cpp
    src/visuals/treasure_vertices.cpp
    src/visuals/contact_shadow.cpp
    src/engine/renderer/fog_curve.cpp
    src/engine/renderer/texture_cache.cpp
    src/engine/scene/character_world.cpp
    src/engine/scene/door_system.cpp
    src/engine/scene/scene.cpp
    src/examples/character_demo.cpp
    src/examples/integration_demo.cpp
    src/examples/navigation_demo.cpp
)
set(DS_UI_SOURCES
    src/ui/title_screen.cpp
    src/ui/title_screen_3ds.cpp
    src/ui/credits_roll.cpp
    src/ui/credits_3ds.cpp
    src/ui/donation_exit_3ds.cpp
    src/ui/character_creator.cpp
    src/ui/character_creator_3ds.cpp
    src/ui/dashboard_view.cpp
    src/ui/equipment_view.cpp
    src/ui/hud_view.cpp
    src/ui/inventory_view.cpp
    src/ui/status_view.cpp
    src/ui/ui_catalog.cpp
    src/ui/ui_draw_list.cpp
    src/ui/ui_gameplay_adapter.cpp
    src/ui/ui_icons.cpp
    src/ui/ui_input.cpp
    src/ui/ui_original_views.cpp
    src/ui/ui_renderer_3ds.cpp
    src/ui/ui_skin.cpp
    src/ui/ui_system.cpp
    src/ui/ui_view_common.cpp
)
target_sources(DarkSouls3DS PRIVATE ${DS_UI_SOURCES})
# Source lighting (docs/LIGHTING_ARCHITECTURE.md): used only when the game loads maps/<map>/lighting.dsl
# (docs/LIGHTING_INTEGRATION.md); without that file the renderer keeps its original path.
set(DS_LIGHTING_SOURCES
    src/lighting/lighting_file.cpp
    src/lighting/lighting_sampler.cpp
    src/lighting/lighting_system.cpp
)
target_sources(DarkSouls3DS PRIVATE ${DS_LIGHTING_SOURCES})
target_compile_options(DarkSouls3DS PRIVATE -Wall -Wextra -Wno-unused-parameter -O2 -fno-rtti -fno-exceptions
                       -ffast-math)
target_include_directories(DarkSouls3DS PRIVATE src)
set_source_files_properties(src/gameplay/ai/original_ai.cpp src/gameplay/ai/original_hollow.cpp
    src/gameplay/ai/original_boss.cpp src/gameplay/ai/original_ai_data.cpp src/gameplay/ai/original_ai_world.cpp src/gameplay/ai/npc_action.cpp PROPERTIES COMPILE_OPTIONS "-fno-fast-math")
# Native resource/equipment scalars and TAE gates need the reviewed float order.
# Reassociation/finite-only assumptions change integer-SP and cancel boundaries.
set_source_files_properties(src/gameplay/character/character_controller.cpp src/main.cpp PROPERTIES COMPILE_OPTIONS "-fno-fast-math")

ctr_add_shader_library(world_shader shaders/world.v.pica)
ctr_add_shader_library(skinned_shader shaders/skinned.v.pica)
ctr_add_shader_library(surface_shader shaders/surface.v.pica)
ctr_add_shader_library(screen_dither_shader shaders/screen_dither.v.pica)
dkp_add_embedded_binary_library(screen_dither_shader_lib screen_dither_shader)
ctr_add_shader_library(picascale_shader shaders/picascale.v.pica)
dkp_add_embedded_binary_library(picascale_shader_lib picascale_shader)

dkp_add_embedded_binary_library(world_shader_lib world_shader)
dkp_add_embedded_binary_library(skinned_shader_lib skinned_shader)
dkp_add_embedded_binary_library(surface_shader_lib surface_shader)
# This executable wraps C3D_UpdateUniforms; do not silently use another ABI/library.
find_library(DS_CITRO3D_LIBRARY NAMES citro3d)
find_file(DS_CITRO3D_UNIFORM_HEADER NAMES c3d/uniforms.h)
if(NOT DS_CITRO3D_LIBRARY OR NOT DS_CITRO3D_UNIFORM_HEADER)
    message(FATAL_ERROR "Uniform shortcut requires the reviewed citro3d 1.7.1-2 SDK")
endif()
include(cmake/VerifyCitro3DUniformABI.cmake)
ds_verify_citro3d_uniform_abi("${DS_CITRO3D_LIBRARY}" "${DS_CITRO3D_UNIFORM_HEADER}")
target_link_libraries(DarkSouls3DS PRIVATE world_shader_lib skinned_shader_lib surface_shader_lib screen_dither_shader_lib picascale_shader_lib citro2d "${DS_CITRO3D_LIBRARY}" ds_lua50)
target_compile_definitions(DarkSouls3DS PRIVATE DS_RENDER_DIAGNOSTICS=$<BOOL:${DS_RENDER_DIAGNOSTICS}>)
if(DS_LINEAR_HEAP_MB)
    target_compile_definitions(DarkSouls3DS PRIVATE DS_LINEAR_HEAP_MB=${DS_LINEAR_HEAP_MB})
endif()
target_compile_definitions(DarkSouls3DS PRIVATE DS_LINEAR_OBSERVER=1)
target_link_options(DarkSouls3DS PRIVATE -Wl,--wrap=linearAlloc,--wrap=linearMemAlign,--wrap=linearFree,--wrap=malloc,--wrap=GX_BindQueue,--wrap=C3D_UpdateUniforms)
set_source_files_properties(${DS_UI_SOURCES} PROPERTIES COMPILE_OPTIONS "-fno-fast-math")

ctr_generate_smdh(DarkSouls3DS.smdh
    NAME "${APP_TITLE}"
    DESCRIPTION "${APP_DESCRIPTION}"
    AUTHOR "${APP_AUTHOR}"
    ICON "${DS_APP_ICON}"
)
ctr_create_3dsx(DarkSouls3DS SMDH DarkSouls3DS.smdh)

# Optional standalone dual-screen UI demo (mock data, no game assets). UI sources are shared with the
# game target above; demo-only mock data and executable stay behind this option.
option(DS_UI_DEMO "Build DualScreenUIDemo.3dsx, the dual-screen UI demo" OFF)
if(DS_UI_DEMO)
    add_executable(DualScreenUIDemo
        src/ui/demo/ui_demo_3ds.cpp
        src/ui/demo/ui_demo_data.cpp
        ${DS_UI_SOURCES}
        ${DS_LIGHTING_SOURCES}
        src/gameplay/progression/progression_state.cpp
        src/gameplay/progression/asylum_events.cpp
        src/gameplay/progression/oscar_controller.cpp
        src/engine/anim/animation.cpp
        src/engine/anim/character.cpp
        src/engine/anim/pose.cpp
        src/engine/assets/scene_file.cpp
        src/engine/renderer/renderer.cpp
        src/engine/renderer/citro3d_fast_draw_3ds.cpp
        src/engine/renderer/screen_dither_3ds.cpp
        src/engine/renderer/picascale/picascale_3ds.cpp
        src/engine/renderer/picascale/picascale_config.cpp
        src/engine/renderer/picascale/dynamic_resolution.cpp
        src/engine/renderer/fog_curve.cpp
        src/engine/renderer/texture_cache.cpp
        src/engine/scene/scene.cpp
    )
    target_compile_options(DualScreenUIDemo PRIVATE -Wall -Wextra -Wno-unused-parameter -O2 -fno-rtti -fno-exceptions
                           -ffast-math)
    target_include_directories(DualScreenUIDemo PRIVATE src)
    target_link_libraries(DualScreenUIDemo PRIVATE world_shader_lib skinned_shader_lib screen_dither_shader_lib picascale_shader_lib citro2d citro3d)
    set_source_files_properties(${DS_UI_SOURCES} src/ui/demo/ui_demo_3ds.cpp src/ui/demo/ui_demo_data.cpp
        PROPERTIES COMPILE_OPTIONS "-fno-fast-math")
    ctr_generate_smdh(DualScreenUIDemo.smdh
        NAME "DualScreenUI demo"
        DESCRIPTION "DarkSouls3DS UI framework demo (mock data)"
        AUTHOR "${APP_AUTHOR}"
    )
    ctr_create_3dsx(DualScreenUIDemo SMDH DualScreenUIDemo.smdh)
endif()

# Optional standalone lighting preview (scripts/build_lighting_preview.sh): fixed Undead Asylum viewpoints
# with characters, source lighting on and off; reads its own copy of one converted map.
option(DS_LIGHTING_PREVIEW "Build LightingPreview.3dsx, the source-lighting before/after preview" OFF)
if(DS_LIGHTING_PREVIEW)
    add_executable(LightingPreview
        src/lighting/preview/lighting_preview_3ds.cpp
        src/lighting/preview/lighting_views.cpp
        src/engine/platform/async_writer.cpp
        src/engine/platform/async_writer_3ds.cpp
        ${DS_LIGHTING_SOURCES}
        src/engine/anim/animation.cpp
        src/engine/anim/character.cpp
        src/engine/anim/pose.cpp
        src/engine/assets/scene_file.cpp
        src/engine/collision/collision_query.cpp
        src/visuals/surface_effects.cpp
        src/visuals/contact_shadow.cpp
        src/visuals/water_file.cpp
        src/visuals/map_effects_file.cpp
        src/visuals/map_effects.cpp
        src/visuals/strike_effects_file.cpp
        src/visuals/strike_visuals.cpp
        src/engine/collision/collision_world.cpp
        src/engine/renderer/renderer.cpp
        src/engine/renderer/citro3d_fast_draw_3ds.cpp
        src/engine/renderer/screen_dither_3ds.cpp
        src/engine/renderer/picascale/picascale_3ds.cpp
        src/engine/renderer/picascale/picascale_config.cpp
        src/engine/renderer/picascale/dynamic_resolution.cpp
        src/engine/renderer/fog_curve.cpp
        src/engine/renderer/texture_cache.cpp
        src/engine/scene/character_world.cpp
        src/engine/scene/scene.cpp
    )
    target_compile_options(LightingPreview PRIVATE -Wall -Wextra -Wno-unused-parameter -O2 -fno-rtti -fno-exceptions
                           -ffast-math)
    target_include_directories(LightingPreview PRIVATE src)
    target_compile_definitions(LightingPreview PRIVATE DS_RENDER_DIAGNOSTICS=1)
    target_link_libraries(LightingPreview PRIVATE world_shader_lib skinned_shader_lib surface_shader_lib screen_dither_shader_lib picascale_shader_lib citro3d)
    ctr_generate_smdh(LightingPreview.smdh
        NAME "Lighting preview"
        DESCRIPTION "DarkSouls3DS source lighting before/after"
        AUTHOR "${APP_AUTHOR}"
    )
    ctr_create_3dsx(LightingPreview SMDH LightingPreview.smdh)
endif()

# Preserve finite-value checks in gameplay while leaving renderer fast-math unchanged.
set_source_files_properties(src/main.cpp src/gameplay/core/world_collision.cpp
    src/visuals/water_file.cpp src/visuals/surface_effects.cpp src/visuals/contact_shadow.cpp
    src/engine/anim/character.cpp src/engine/nav/agent_motion.cpp
    src/engine/combat/character_volumes.cpp
    src/gameplay/camera/third_person_camera.cpp src/gameplay/camera/target_lock.cpp
    src/gameplay/cutscene/cutscene_controller.cpp
    src/gameplay/cutscene/crow_transfer.cpp
    src/gameplay/cutscene/story_scene.cpp
    src/gameplay/progression/progression_state.cpp
    src/gameplay/progression/asylum_events.cpp
    src/gameplay/progression/oscar_controller.cpp
    src/gameplay/progression/oscar_dialogue.cpp
    src/gameplay/progression/firelink_lift.cpp
    src/gameplay/progression/map_encounters.cpp
    src/gameplay/combat/people_source.cpp
    src/gameplay/progression/item_catalog.cpp
    src/gameplay/events/event_data.cpp
    src/gameplay/events/event_vm.cpp
    src/gameplay/boss/asylum_demon_controller.cpp
    src/gameplay/boss/asylum_demon_runtime.cpp
    src/gameplay/character/character_controller.cpp src/gameplay/combat/npc_attack.cpp
    src/gameplay/ai/hollow_ai.cpp
    src/gameplay/ai/hollow_ai_navigation.cpp
    src/gameplay/character/player_items.cpp
    src/gameplay/character/player_magic.cpp
    src/gameplay/progression/player_effects.cpp
    src/gameplay/progression/save_location.cpp
    src/gameplay/progression/save_queue.cpp
    src/gameplay/combat/projectiles.cpp
    PROPERTIES COMPILE_OPTIONS "-fno-fast-math")






# The extracted orchestration retains main.cpp's precise FP contract.
set_source_files_properties(${DS_RUNTIME_SOURCES} PROPERTIES COMPILE_OPTIONS "-fno-fast-math")
set_source_files_properties(src/engine/assets/scene_file.cpp PROPERTIES COMPILE_OPTIONS "-fno-fast-math")
