cmake_minimum_required(VERSION 3.13)
# Host build of the platform-independent engine code (loader, streaming, visibility, collision,
# camera) under AddressSanitizer + UndefinedBehaviorSanitizer. Run via scripts/run_tests.sh.
project(DarkSouls3DS_engine_tests CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_executable(audio_tests test_audio_main.cpp test_audio.cpp ${SRC}/engine/audio/audio_system.cpp
    ${SRC}/engine/audio/ambience_system.cpp ${SRC}/engine/audio/sound_places.cpp ${SRC}/engine/audio/sample_cache.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(audio_tests PRIVATE ${SRC})
target_compile_options(audio_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(audio_tests PRIVATE -fsanitize=address,undefined)

add_executable(scene_spawn_probe_tests test_scene_spawn_probe.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(scene_spawn_probe_tests PRIVATE ${SRC})
target_compile_options(scene_spawn_probe_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(scene_spawn_probe_tests PRIVATE -fsanitize=address,undefined -Wl,--wrap=malloc)

add_executable(critical_action_tests test_critical_actions.cpp ${SRC}/engine/combat/combat_world.cpp)
target_include_directories(critical_action_tests PRIVATE ${SRC})
target_compile_options(critical_action_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(critical_action_tests PRIVATE -fsanitize=address,undefined)

add_executable(npc_memory_tests test_npc_memory.cpp ${SRC}/engine/anim/animation.cpp
    ${SRC}/engine/anim/pose.cpp ${SRC}/engine/anim/character.cpp ${SRC}/engine/anim/composite_character.cpp
    ${SRC}/engine/scene/character_world.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(npc_memory_tests PRIVATE ${SRC})
target_compile_options(npc_memory_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(npc_memory_tests PRIVATE -fsanitize=address,undefined -Wl,--wrap=malloc -Wl,--wrap=realloc)

# Compact character files (dsconv.compact_keys) against their full ones: compact_keys_tests <full root> <compact root>.
add_executable(compact_keys_tests test_compact_keys.cpp ${SRC}/engine/anim/animation.cpp
    ${SRC}/engine/anim/pose.cpp ${SRC}/engine/anim/character.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(compact_keys_tests PRIVATE ${SRC})
target_compile_options(compact_keys_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined)
target_link_options(compact_keys_tests PRIVATE -fsanitize=address,undefined)

add_executable(burg_memory_tests test_burg_memory.cpp
    ${SRC}/engine/scene/scene.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(burg_memory_tests PRIVATE ${SRC})
target_compile_options(burg_memory_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(burg_memory_tests PRIVATE -fsanitize=address,undefined)

add_executable(background_streaming_tests test_background_streaming.cpp
    ${SRC}/engine/scene/scene.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(background_streaming_tests PRIVATE ${SRC})
target_compile_options(background_streaming_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(background_streaming_tests PRIVATE -fsanitize=address,undefined)

add_executable(engine_tests
    test_engine.cpp
    test_animation.cpp
    test_collision_query.cpp
    test_navigation.cpp
    test_camera.cpp
    test_cutscene.cpp
    test_cutscene_camera_diagnostic.cpp
    test_cutscene_sound_playback.cpp
    test_remo_actor_playback.cpp
    test_progression.cpp
    test_doors.cpp
    test_audio.cpp
    test_combat.cpp
    test_boss.cpp
    test_enemy_ai.cpp
    test_agent_motion.cpp
    test_async_writer.cpp
    test_profiler.cpp
    test_core.cpp
    test_composite_character.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/audio/ambience_system.cpp
    ${SRC}/engine/audio/sound_places.cpp
    ${SRC}/engine/audio/audio_system.cpp ${SRC}/engine/audio/sample_cache.cpp
    ${SRC}/engine/scene/scene.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/combat/combat_world.cpp
    ${SRC}/engine/combat/boss_actor.cpp
    ${SRC}/engine/combat/character_volumes.cpp
    ${SRC}/engine/nav/navmesh.cpp
    ${SRC}/engine/nav/nav_query.cpp
    ${SRC}/engine/nav/ladders.cpp
    ${SRC}/engine/nav/agent_motion.cpp
    ${SRC}/engine/camera/free_camera.cpp
    ${SRC}/engine/camera/camera.cpp
    ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/anim/composite_character.cpp
    ${SRC}/engine/anim/pose.cpp
    ${SRC}/engine/anim/animation.cpp
    ${SRC}/engine/scene/character_world.cpp
    ${SRC}/engine/scene/door_system.cpp
    ${SRC}/gameplay/cutscene/cutscene_controller.cpp
    ${SRC}/gameplay/cutscene/cutscene_camera_diagnostic.cpp
    ${SRC}/gameplay/cutscene/cutscene_sound_playback.cpp
    ${SRC}/gameplay/cutscene/remo_actor_playback.cpp
    ${SRC}/gameplay/progression/progression_state.cpp
    ${SRC}/gameplay/progression/asylum_events.cpp
    ${SRC}/gameplay/progression/oscar_controller.cpp
    ${SRC}/gameplay/core/world_collision.cpp
    ${SRC}/gameplay/boss/asylum_demon_controller.cpp
    ${SRC}/gameplay/boss/asylum_demon_runtime.cpp
    ${SRC}/gameplay/character/character_controller.cpp
    ${SRC}/gameplay/combat/npc_attack.cpp
    ${SRC}/gameplay/ai/hollow_ai.cpp
    ${SRC}/gameplay/ai/hollow_ai_navigation.cpp
    ${SRC}/examples/character_demo.cpp
    ${SRC}/examples/navigation_demo.cpp
    ${SRC}/examples/integration_demo.cpp
    ${SRC}/engine/profiling/spatial_benchmark.cpp
    ${SRC}/engine/platform/async_writer.cpp
    ${SRC}/engine/platform/async_writer_3ds.cpp
    ${SRC}/engine/profiling/profiler.cpp
)
target_include_directories(engine_tests PRIVATE ${SRC})
# The console's writer thread runs on a host stand-in for the libctru calls it makes.
set_source_files_properties(test_async_writer.cpp ${SRC}/engine/platform/async_writer_3ds.cpp
                            PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/fake_3ds)
set_source_files_properties(${SRC}/engine/anim/character.cpp ${SRC}/engine/nav/agent_motion.cpp
                            PROPERTIES COMPILE_OPTIONS "-fno-fast-math")
find_package(Threads REQUIRED)
target_link_libraries(engine_tests PRIVATE Threads::Threads)
target_compile_options(engine_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer
                       -fno-sanitize-recover=undefined)
target_link_options(engine_tests PRIVATE -fsanitize=address,undefined)

# Animation benchmark: optimised, no sanitizers (host timings are relative, not Old 3DS numbers).
add_executable(anim_bench
    bench_anim.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/anim/pose.cpp
    ${SRC}/engine/anim/animation.cpp
)
target_include_directories(anim_bench PRIVATE ${SRC})
target_compile_options(anim_bench PRIVATE -O2 -Wall -Wextra -ffast-math)

# Usage example of the public animation API (synthetic character, no game data).
add_executable(anim_example
    example_animation.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/anim/pose.cpp
    ${SRC}/engine/anim/animation.cpp
)
target_include_directories(anim_example PRIVATE ${SRC})
target_compile_options(anim_example PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined)
target_link_options(anim_example PRIVATE -fsanitize=address,undefined)

# Usage example of the public collision and navigation APIs (real map if given, else a synthetic room).
add_executable(spatial_example
    example_spatial.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/nav/navmesh.cpp
    ${SRC}/engine/nav/nav_query.cpp
)
target_include_directories(spatial_example PRIVATE ${SRC})
target_compile_options(spatial_example PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined)
target_link_options(spatial_example PRIVATE -fsanitize=address,undefined)

# Spatial query benchmark (optimised, no sanitizers).
add_executable(spatial_bench
    bench_spatial.cpp
    ${SRC}/engine/profiling/spatial_benchmark.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/nav/navmesh.cpp
    ${SRC}/engine/nav/nav_query.cpp
)
target_include_directories(spatial_bench PRIVATE ${SRC})
target_compile_options(spatial_bench PRIVATE -O2 -Wall -Wextra -ffast-math)

# Usage example of the boss engine API (BossActor) on a map converted with --char-combat c2232.
add_executable(boss_example
    example_boss.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/anim/pose.cpp
    ${SRC}/engine/anim/animation.cpp
    ${SRC}/engine/scene/character_world.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/combat/combat_world.cpp
    ${SRC}/engine/combat/character_volumes.cpp
    ${SRC}/engine/combat/boss_actor.cpp
)
target_include_directories(boss_example PRIVATE ${SRC})
target_compile_options(boss_example PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined)
target_link_options(boss_example PRIVATE -fsanitize=address,undefined)

# Boss per-frame engine work (optimised, no sanitizers; host timings are relative).
add_executable(boss_bench
    bench_boss.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/anim/pose.cpp
    ${SRC}/engine/anim/animation.cpp
    ${SRC}/engine/scene/character_world.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/combat/combat_world.cpp
    ${SRC}/engine/combat/character_volumes.cpp
    ${SRC}/engine/combat/boss_actor.cpp
)
target_include_directories(boss_bench PRIVATE ${SRC})
target_compile_options(boss_bench PRIVATE -O2 -Wall -Wextra -ffast-math)

# Replay of a console run's player and camera collision work, file grid vs BVH (optimised, no
# sanitizers; host timings are relative): encounter_replay_bench <map_dir> <gameplay csv> [repeats].
add_executable(encounter_replay_bench
    bench_encounter_replay.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/nav/navmesh.cpp
    ${SRC}/engine/nav/ladders.cpp
    ${SRC}/gameplay/core/world_collision.cpp
    ${SRC}/gameplay/character/character_controller.cpp
    ${SRC}/gameplay/camera/third_person_camera.cpp
)
target_include_directories(encounter_replay_bench PRIVATE ${SRC})
target_compile_options(encounter_replay_bench PRIVATE -O2 -Wall -Wextra -ffast-math)

# Real streaming worker with a host DSP recorder: checks buffer clock and channel ownership,
# not audible hardware output. Keeps the existing async-writer shim unchanged.
add_executable(music_streamer_tests test_music_streamer.cpp ${SRC}/engine/platform/audio_3ds.cpp ${SRC}/engine/platform/slot_reader_3ds.cpp ${SRC}/engine/audio/sample_cache.cpp)
target_include_directories(music_streamer_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/fake_audio_3ds ${SRC})
target_compile_options(music_streamer_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(music_streamer_tests PRIVATE -fsanitize=address,undefined)
target_link_libraries(music_streamer_tests PRIVATE Threads::Threads)

add_executable(dialogue_voice_tests test_dialogue_voice.cpp ${SRC}/engine/platform/audio_3ds.cpp ${SRC}/engine/platform/slot_reader_3ds.cpp ${SRC}/engine/audio/sample_cache.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(dialogue_voice_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/fake_audio_3ds ${SRC})
target_compile_options(dialogue_voice_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(dialogue_voice_tests PRIVATE -fsanitize=address,undefined)
target_link_libraries(dialogue_voice_tests PRIVATE Threads::Threads)

# The main thread between the two loads of a reader queue pass: blob_reader_3ds.cpp itself, with a
# pause of the test's at queuedStep (DS_QUEUED_STEP_PAUSE), on the fake libctru threads (fake_audio_3ds, as io_lifecycle_tests).
add_executable(blob_queue_step_tests test_blob_queue_step.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(blob_queue_step_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/fake_audio_3ds ${SRC})
target_compile_options(blob_queue_step_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(blob_queue_step_tests PRIVATE -fsanitize=address,undefined)
target_link_libraries(blob_queue_step_tests PRIVATE Threads::Threads)

add_executable(io_lifecycle_tests test_io_lifecycle.cpp
    ${SRC}/engine/platform/audio_3ds.cpp ${SRC}/engine/platform/slot_reader_3ds.cpp ${SRC}/engine/audio/sample_cache.cpp ${SRC}/engine/platform/blob_reader_3ds.cpp
    ${SRC}/engine/platform/async_writer.cpp ${SRC}/engine/platform/async_writer_3ds.cpp
    ${SRC}/gameplay/progression/save_queue.cpp ${SRC}/gameplay/progression/save_worker_3ds.cpp
    ${SRC}/gameplay/progression/progression_state.cpp ${SRC}/gameplay/progression/asylum_events.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(io_lifecycle_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/fake_audio_3ds ${SRC})
target_compile_options(io_lifecycle_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(io_lifecycle_tests PRIVATE -fsanitize=address,undefined -Wl,--wrap=write -Wl,--wrap=fread -Wl,--wrap=__fread_chk)
target_link_libraries(io_lifecycle_tests PRIVATE Threads::Threads)

add_executable(save_file_trace_tests test_save_file_trace.cpp ${SRC}/gameplay/progression/save_queue.cpp
    ${SRC}/gameplay/progression/progression_state.cpp ${SRC}/gameplay/progression/asylum_events.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(save_file_trace_tests PRIVATE ${SRC})
target_compile_options(save_file_trace_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(save_file_trace_tests PRIVATE -fsanitize=address,undefined -Wl,--wrap=write -Wl,--wrap=read -Wl,--wrap=__read_chk -Wl,--wrap=rename)

# Actual NDSP backend with the existing host recorder: CPU SDAT reclamation must preserve every
# metadata view and the independent DSP sample copy, including moving/failed realloc paths.
add_executable(sound_bank_memory_tests test_sound_bank_memory.cpp
    ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/audio/audio_system.cpp
    ${SRC}/engine/platform/audio_3ds.cpp ${SRC}/engine/platform/slot_reader_3ds.cpp ${SRC}/engine/audio/sample_cache.cpp)
target_include_directories(sound_bank_memory_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/fake_audio_3ds ${SRC})
target_compile_options(sound_bank_memory_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(sound_bank_memory_tests PRIVATE -fsanitize=address,undefined -Wl,--wrap=realloc)
target_link_libraries(sound_bank_memory_tests PRIVATE Threads::Threads)

# Exact in-memory REMO representation; uses the real reader, source models and sampler.
add_executable(remo_pose_memory_tests test_remo_pose_memory.cpp
    ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/anim/pose.cpp ${SRC}/engine/scene/scene.cpp
    ${SRC}/engine/camera/camera.cpp ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/gameplay/cutscene/cutscene_controller.cpp
    ${SRC}/gameplay/cutscene/cutscene_camera_diagnostic.cpp
    ${SRC}/gameplay/cutscene/remo_actor_playback.cpp)
target_include_directories(remo_pose_memory_tests PRIVATE ${SRC})
target_compile_options(remo_pose_memory_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(remo_pose_memory_tests PRIVATE -fsanitize=address,undefined)

add_executable(crow_transfer_tests test_crow_transfer.cpp
    ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/anim/pose.cpp ${SRC}/engine/scene/scene.cpp
    ${SRC}/engine/camera/camera.cpp ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/audio/audio_system.cpp ${SRC}/engine/audio/sample_cache.cpp
    ${SRC}/gameplay/cutscene/cutscene_controller.cpp
    ${SRC}/gameplay/cutscene/cutscene_camera_diagnostic.cpp
    ${SRC}/gameplay/cutscene/cutscene_sound_playback.cpp
    ${SRC}/gameplay/cutscene/remo_actor_playback.cpp
    ${SRC}/gameplay/cutscene/crow_transfer.cpp ${SRC}/gameplay/cutscene/story_scene.cpp)
target_include_directories(crow_transfer_tests PRIVATE ${SRC})
target_compile_options(crow_transfer_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(crow_transfer_tests PRIVATE -fsanitize=address,undefined)

add_executable(story_scene_tests test_story_scene.cpp ${SRC}/gameplay/cutscene/story_scene.cpp ${SRC}/engine/anim/character.cpp ${SRC}/engine/anim/pose.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(story_scene_tests PRIVATE ${SRC})
target_compile_options(story_scene_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(story_scene_tests PRIVATE -fsanitize=address,undefined)

add_executable(logger_completeness_tests test_log_completeness.cpp ${SRC}/app/app_log.cpp
    ${SRC}/engine/platform/async_writer.cpp ${SRC}/engine/platform/async_writer_3ds.cpp)
target_include_directories(logger_completeness_tests PRIVATE fake_3ds ${SRC})
target_compile_options(logger_completeness_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(logger_completeness_tests PRIVATE -fsanitize=address,undefined)
target_link_libraries(logger_completeness_tests PRIVATE Threads::Threads)

add_executable(logger_finalization_tests test_logger_finalization.cpp ${SRC}/app/app_log.cpp
    ${SRC}/engine/platform/async_writer.cpp ${SRC}/engine/platform/async_writer_3ds.cpp)
target_include_directories(logger_finalization_tests PRIVATE fake_3ds ${SRC})
target_compile_options(logger_finalization_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(logger_finalization_tests PRIVATE -fsanitize=address,undefined
    -Wl,--wrap=open -Wl,--wrap=write -Wl,--wrap=close)
target_link_libraries(logger_finalization_tests PRIVATE Threads::Threads)

add_executable(bomb_presentation_tests test_bomb_presentation.cpp ${SRC}/visuals/bomb_fx_file.cpp ${SRC}/engine/assets/scene_file.cpp)
add_executable(fog_gate_tests test_fog_gate.cpp ${SRC}/visuals/fog_gate.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(fog_gate_tests PRIVATE ${SRC})
target_compile_options(fog_gate_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(fog_gate_tests PRIVATE -fsanitize=address,undefined)
target_include_directories(bomb_presentation_tests PRIVATE ${SRC})
target_compile_options(bomb_presentation_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(bomb_presentation_tests PRIVATE -fsanitize=address,undefined)

add_executable(death_audio_tail_tests test_death_audio_tail.cpp ${SRC}/engine/platform/audio_3ds.cpp ${SRC}/engine/platform/slot_reader_3ds.cpp ${SRC}/engine/audio/sample_cache.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(death_audio_tail_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/fake_audio_3ds ${SRC})
target_compile_options(death_audio_tail_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(death_audio_tail_tests PRIVATE -fsanitize=address,undefined)
target_link_libraries(death_audio_tail_tests PRIVATE Threads::Threads)

add_executable(cinematic_video_tests test_cinematic_video.cpp ${SRC}/gameplay/cutscene/cinematic_video.cpp)
target_include_directories(cinematic_video_tests PRIVATE ${SRC})
target_compile_options(cinematic_video_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(cinematic_video_tests PRIVATE -fsanitize=address,undefined)

add_executable(breakable_file_tests test_breakable_file.cpp ${SRC}/engine/assets/breakable_file.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(breakable_file_tests PRIVATE ${SRC})
target_compile_options(breakable_file_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(breakable_file_tests PRIVATE -fsanitize=address,undefined)

# Breakable-prop collision parts: removePart, skip_part_flags, camera adapter. Counts allocations
# by wrapping malloc, so the wrapped symbols must stay in this executable's own objects.
add_executable(collision_remove_part_tests test_collision_remove_part.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/gameplay/core/world_collision.cpp)
target_include_directories(collision_remove_part_tests PRIVATE ${SRC})
target_compile_options(collision_remove_part_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(collision_remove_part_tests PRIVATE -fsanitize=address,undefined
    -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc)

# CollisionWorld on collision.bvh without the file's grid (dropCollisionGrid): collision_grid_drop_tests MAP_DIR...
add_executable(collision_grid_drop_tests test_collision_grid_drop.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp)
target_include_directories(collision_grid_drop_tests PRIVATE ${SRC})
target_compile_options(collision_grid_drop_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(collision_grid_drop_tests PRIVATE -fsanitize=address,undefined)

# Scene run mask for breakable props: setBreakableMask / hideBreakable, re-applied on every blob read.
add_executable(breakable_mask_tests test_breakable_mask.cpp
    ${SRC}/engine/scene/scene.cpp ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/assets/breakable_file.cpp)
target_include_directories(breakable_mask_tests PRIVATE ${SRC})
target_compile_options(breakable_mask_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(breakable_mask_tests PRIVATE -fsanitize=address,undefined)

# Several vertical collision parts (CollisionWorld::bindVerticalPart / setVerticalOffset).
add_executable(collision_vertical_parts_tests test_collision_vertical_parts.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp
    ${SRC}/gameplay/core/world_collision.cpp)
target_include_directories(collision_vertical_parts_tests PRIVATE ${SRC})
target_compile_options(collision_vertical_parts_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined
    -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(collision_vertical_parts_tests PRIVATE -fsanitize=address,undefined)
