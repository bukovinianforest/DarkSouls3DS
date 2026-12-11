cmake_minimum_required(VERSION 3.13)
project(RenderLabContracts CXX)
set(CMAKE_CXX_STANDARD 17)
add_executable(renderlab_tests test_renderlab.cpp
    ../../src/engine/renderer/render_settings.cpp ../../src/engine/renderer/render_preset.cpp
    ../../src/ui/renderlab_view.cpp ../../src/ui/ui_input.cpp ../../src/ui/ui_draw_list.cpp)
target_include_directories(renderlab_tests PRIVATE ../../src)
target_compile_options(renderlab_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -ffunction-sections -fdata-sections -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(renderlab_tests PRIVATE -fsanitize=address,undefined -Wl,--gc-sections
    -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc)
add_executable(renderer_live_tests test_renderer_live.cpp
    ../../src/engine/renderer/renderer.cpp ../../src/engine/renderer/render_settings.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp)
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
    ../../src/engine/renderer/renderer.cpp ../../src/engine/renderer/render_settings.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp)
target_include_directories(world_source_draw_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(world_source_draw_tests PRIVATE DS_RENDER_DIAGNOSTICS=0)
target_compile_options(world_source_draw_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(world_source_draw_tests PRIVATE -fsanitize=address,undefined)

# Per-draw alpha combiner/test/blend state across world material families (real DSM, GPU call spy).
add_executable(alpha_state_transitions_tests test_alpha_state_transitions.cpp
    ../../src/engine/renderer/renderer.cpp ../../src/engine/renderer/render_settings.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp)
target_include_directories(alpha_state_transitions_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(alpha_state_transitions_tests PRIVATE DS_RENDER_DIAGNOSTICS=0)
target_compile_options(alpha_state_transitions_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(alpha_state_transitions_tests PRIVATE -fsanitize=address,undefined)

# Texture imports against the frame: tex3ds' VRAM staging buffer and citro3d's copy queue (gpu_spy
# texture_mock::t3x_files), and synchronous reads from Scene::commitBlob with background textures.
add_executable(texture_import_frame_tests test_texture_import_frame.cpp
    ../../src/engine/renderer/renderer.cpp ../../src/engine/renderer/render_settings.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp)
target_include_directories(texture_import_frame_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(texture_import_frame_tests PRIVATE DS_RENDER_DIAGNOSTICS=0 DS_LINEAR_OBSERVER=1)
target_compile_options(texture_import_frame_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(texture_import_frame_tests PRIVATE -fsanitize=address,undefined)

# Renderer::loadCharacter from memory (the debris pack's textures) against the file overload.
add_executable(character_memory_tests test_character_memory.cpp
    ../../src/engine/renderer/renderer.cpp ../../src/engine/renderer/render_settings.cpp
    ../../src/engine/renderer/texture_cache.cpp ../../src/engine/renderer/fog_curve.cpp
    ../../src/engine/scene/scene.cpp ../../src/engine/assets/scene_file.cpp
    ../../src/engine/anim/character.cpp ../../src/lighting/lighting_system.cpp
    ../../src/lighting/lighting_file.cpp ../../src/lighting/lighting_sampler.cpp)
target_include_directories(character_memory_tests PRIVATE gpu_spy ../../src)
target_compile_definitions(character_memory_tests PRIVATE DS_RENDER_DIAGNOSTICS=0 DS_LINEAR_OBSERVER=1)
target_compile_options(character_memory_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(character_memory_tests PRIVATE -fsanitize=address,undefined)
