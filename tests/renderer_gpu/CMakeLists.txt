cmake_minimum_required(VERSION 3.13)
project(RendererContracts CXX)
set(CMAKE_CXX_STANDARD 17)
# Renderer's PicaScale members: the host-buildable controller/config and a GPU-pass stub (no rasterizer).
set(PICASCALE_HOST_SOURCES ../../src/engine/renderer/picascale/picascale_config.cpp
    ../../src/engine/renderer/picascale/dynamic_resolution.cpp picascale_pass_stub.cpp)
add_executable(renderer_live_tests test_renderer_live.cpp
    ../../src/engine/renderer/renderer.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp
    ${PICASCALE_HOST_SOURCES})
target_include_directories(renderer_live_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(renderer_live_tests PRIVATE DS_RENDER_DIAGNOSTICS=0)
target_compile_options(renderer_live_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(renderer_live_tests PRIVATE -fsanitize=address,undefined)

# The 3DS-only citro3d uniform wrapper against a stand-in for the public dirty flags.
add_executable(uniform_update_tests test_uniform_update.cpp ../../src/engine/renderer/citro3d_uniforms_3ds.cpp)
target_include_directories(uniform_update_tests PRIVATE uniform_spy)
target_compile_options(uniform_update_tests PRIVATE -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(uniform_update_tests PRIVATE -fsanitize=address,undefined)

add_executable(world_source_draw_tests test_world_source_draw.cpp
    ../../src/engine/renderer/renderer.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp
    ${PICASCALE_HOST_SOURCES})
target_include_directories(world_source_draw_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(world_source_draw_tests PRIVATE DS_RENDER_DIAGNOSTICS=0)
target_compile_options(world_source_draw_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(world_source_draw_tests PRIVATE -fsanitize=address,undefined)

# Per-draw alpha combiner/test/blend state across world material families (real DSM, GPU call spy).
add_executable(alpha_state_transitions_tests test_alpha_state_transitions.cpp
    ../../src/engine/renderer/renderer.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp
    ${PICASCALE_HOST_SOURCES})
target_include_directories(alpha_state_transitions_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(alpha_state_transitions_tests PRIVATE DS_RENDER_DIAGNOSTICS=0)
target_compile_options(alpha_state_transitions_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(alpha_state_transitions_tests PRIVATE -fsanitize=address,undefined)

# Texture imports against the frame: tex3ds' VRAM staging buffer and citro3d's copy queue (gpu_spy
# texture_mock::t3x_files), and synchronous reads from Scene::commitBlob with background textures.
add_executable(texture_import_frame_tests test_texture_import_frame.cpp
    ../../src/engine/renderer/renderer.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp
    ${PICASCALE_HOST_SOURCES})
target_include_directories(texture_import_frame_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(texture_import_frame_tests PRIVATE DS_RENDER_DIAGNOSTICS=0 DS_LINEAR_OBSERVER=1)
target_compile_options(texture_import_frame_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(texture_import_frame_tests PRIVATE -fsanitize=address,undefined)

# Renderer::loadCharacter from memory (the debris pack's textures) against the file overload.
add_executable(character_memory_tests test_character_memory.cpp
    ../../src/engine/renderer/renderer.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp
    ${PICASCALE_HOST_SOURCES})
target_include_directories(character_memory_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(character_memory_tests PRIVATE DS_RENDER_DIAGNOSTICS=0 DS_LINEAR_OBSERVER=1)
target_compile_options(character_memory_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(character_memory_tests PRIVATE -fsanitize=address,undefined)

# Renderer::setPicaScale at runtime (System menu): apply at beginFrame, allocate/release, VRAM refusal.
add_executable(picascale_switch_tests test_picascale_switch.cpp
    ../../src/engine/renderer/renderer.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp
    ../../src/engine/renderer/picascale/picascale_config.cpp
    ../../src/engine/renderer/picascale/dynamic_resolution.cpp)
target_include_directories(picascale_switch_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(picascale_switch_tests PRIVATE DS_RENDER_DIAGNOSTICS=0)
target_compile_options(picascale_switch_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(picascale_switch_tests PRIVATE -fsanitize=address,undefined)

# The player's bending weapons and pack armour (weapon_rig.cpp, weapon_pack_gpu.cpp) on the real Renderer: every texture and
# vertex block of a piece that was taken off is freed.
add_executable(player_model_release_tests test_player_model_release.cpp
    ../../src/runtime/weapon_rig.cpp ../../src/runtime/weapon_pack_gpu.cpp ../../src/runtime/weapon_pack_residency.cpp
    ../../src/engine/renderer/renderer.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/engine/anim/composite_character.cpp ../../src/engine/anim/pose.cpp
    ../../src/lighting/lighting_system.cpp ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp
    ${PICASCALE_HOST_SOURCES})
target_include_directories(player_model_release_tests PRIVATE player_spy gpu_spy ../../src)
target_compile_definitions(player_model_release_tests PRIVATE DS_RENDER_DIAGNOSTICS=0)
target_compile_options(player_model_release_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -ffunction-sections -fdata-sections
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(player_model_release_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections)
# Wind in plants: the uniform per draw through both submission branches (fast_draw_spy.h).
add_executable(foliage_sway_tests test_foliage_sway.cpp
    ../../src/engine/renderer/renderer.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp
    ${PICASCALE_HOST_SOURCES})
target_include_directories(foliage_sway_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(foliage_sway_tests PRIVATE DS_RENDER_DIAGNOSTICS=0)
target_compile_options(foliage_sway_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -include ${CMAKE_CURRENT_SOURCE_DIR}/fast_draw_spy.h -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(foliage_sway_tests PRIVATE -fsanitize=address,undefined)
# The depth mapping of decals per draw, in both passes, both eyes and both submission branches (fast_draw_spy.h).
add_executable(decal_depth_state_tests test_decal_depth_state.cpp
    ../../src/engine/renderer/renderer.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp
    ${PICASCALE_HOST_SOURCES})
target_include_directories(decal_depth_state_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(decal_depth_state_tests PRIVATE DS_RENDER_DIAGNOSTICS=0)
target_compile_options(decal_depth_state_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -include ${CMAKE_CURRENT_SOURCE_DIR}/fast_draw_spy.h -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(decal_depth_state_tests PRIVATE -fsanitize=address,undefined)
