cmake_minimum_required(VERSION 3.13)
project(RendererContracts CXX)
set(CMAKE_CXX_STANDARD 17)
add_executable(merchant_visual_zone_tests test_merchant_visual_zone.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/scene/scene.cpp
    ../../src/engine/collision/collision_world.cpp)
target_include_directories(merchant_visual_zone_tests PRIVATE ../../src)
target_compile_options(merchant_visual_zone_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(merchant_visual_zone_tests PRIVATE -fsanitize=address,undefined)
add_executable(world_material_tests test_world_material.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(world_material_tests PRIVATE ../../src)
target_compile_options(world_material_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(world_material_tests PRIVATE -fsanitize=address,undefined)
add_executable(renderer_contracts test_renderer_contracts.cpp test_streaming_quality.cpp test_streaming_lookahead.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/scene/scene.cpp)
target_include_directories(renderer_contracts PRIVATE ../../src)
target_compile_options(renderer_contracts PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(renderer_contracts PRIVATE -fsanitize=address,undefined)

add_executable(visual_view_contracts test_visual_views.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/scene/scene.cpp
    ../../src/engine/collision/collision_world.cpp ../../src/lighting/preview/lighting_views.cpp)
target_include_directories(visual_view_contracts PRIVATE ../../src)
target_compile_options(visual_view_contracts PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(visual_view_contracts PRIVATE -fsanitize=address,undefined)

add_executable(contact_shadow_tests test_contact_shadow.cpp ../../src/visuals/contact_shadow.cpp
    ../../src/engine/collision/collision_query.cpp ../../src/engine/collision/collision_world.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/lighting/preview/lighting_views.cpp)
target_include_directories(contact_shadow_tests PRIVATE ../../src)
target_compile_options(contact_shadow_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(contact_shadow_tests PRIVATE -fsanitize=address,undefined)

add_executable(character_material_tests test_character_material.cpp ../../src/engine/anim/character.cpp
    ../../src/engine/assets/scene_file.cpp)
target_include_directories(character_material_tests PRIVATE ../../src)
target_compile_options(character_material_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(character_material_tests PRIVATE -fsanitize=address,undefined)

add_executable(character_lod_tests test_character_lod.cpp ../../src/engine/anim/character.cpp
    ../../src/engine/assets/scene_file.cpp)
target_include_directories(character_lod_tests PRIVATE ../../src)
target_compile_options(character_lod_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(character_lod_tests PRIVATE -fsanitize=address,undefined)

add_executable(texture_lifetime_tests test_texture_lifetime.cpp ../../src/engine/renderer/texture_cache.cpp
               ../../src/engine/assets/scene_file.cpp)
target_include_directories(texture_lifetime_tests PRIVATE mock_textures ../../src)
target_compile_definitions(texture_lifetime_tests PRIVATE DS_LINEAR_OBSERVER=1)  # observations come from the test
target_compile_options(texture_lifetime_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(texture_lifetime_tests PRIVATE -fsanitize=address,undefined)

add_executable(streaming_saturation_tests test_streaming_saturation.cpp test_streaming_quality.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/scene/scene.cpp)
target_include_directories(streaming_saturation_tests PRIVATE ../../src)
target_compile_options(streaming_saturation_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(streaming_saturation_tests PRIVATE -fsanitize=address,undefined)
add_executable(owner_streaming_tests test_owner_streaming.cpp test_streaming_quality.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/scene/scene.cpp)
target_include_directories(owner_streaming_tests PRIVATE ../../src)
target_compile_options(owner_streaming_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(owner_streaming_tests PRIVATE -fsanitize=address,undefined)

# Scene compiled with its exhaustive self-check: the pruned block pass against full scans.
add_executable(scene_selfcheck_tests test_scene_selfcheck.cpp test_streaming_quality.cpp test_streaming_lookahead.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/scene/scene.cpp)
target_include_directories(scene_selfcheck_tests PRIVATE ../../src)
target_compile_definitions(scene_selfcheck_tests PRIVATE DS_SCENE_SELF_CHECK=1)
target_compile_options(scene_selfcheck_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(scene_selfcheck_tests PRIVATE -fsanitize=address,undefined)

add_executable(visual_zone_roles_tests test_visual_zone_roles.cpp
    ../../src/engine/collision/collision_query.cpp ../../src/engine/collision/collision_world.cpp ../../src/engine/assets/scene_file.cpp)
target_include_directories(visual_zone_roles_tests PRIVATE ../../src)
target_compile_options(visual_zone_roles_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(visual_zone_roles_tests PRIVATE -fsanitize=address,undefined)

add_executable(adjacent_visuals_tests test_adjacent_visuals.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/scene/scene.cpp ../../src/lighting/lighting_file.cpp)
target_include_directories(adjacent_visuals_tests PRIVATE ../../src)
target_compile_options(adjacent_visuals_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(adjacent_visuals_tests PRIVATE -fsanitize=address,undefined)

add_executable(local_player_visibility_tests test_local_player_visibility.cpp)
target_include_directories(local_player_visibility_tests PRIVATE ../../src)
target_compile_options(local_player_visibility_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(local_player_visibility_tests PRIVATE -fsanitize=address,undefined)

# Queued coverage reads on a real map against a reader that follows ThreadedBlobReader's batch
# rules: free-block capacity per allocation, commits per update, texture holds and cleanup.
add_executable(queued_coverage_tests test_queued_coverage.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/scene/scene.cpp)
target_include_directories(queued_coverage_tests PRIVATE ../../src)
target_compile_options(queued_coverage_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(queued_coverage_tests PRIVATE -fsanitize=address,undefined)

# Real-map static views replayed under a first-fit linear heap model with deferred frees:
# optional detail above the largest free block must not evict and reload worse detail in a loop.
add_executable(streaming_capacity_tests test_streaming_capacity.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/scene/scene.cpp
    ../../src/engine/collision/collision_world.cpp)
target_include_directories(streaming_capacity_tests PRIVATE ../../src)
target_compile_options(streaming_capacity_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(streaming_capacity_tests PRIVATE -fsanitize=address,undefined)

# clusters.dct: the runs of a batch in view (optional arguments: <bundle>/maps/<map> ...)
add_executable(cluster_draw_tests test_cluster_draws.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/scene/scene.cpp)
target_include_directories(cluster_draw_tests PRIVATE ../../src)
target_compile_options(cluster_draw_tests PRIVATE -Wall -Wextra -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(cluster_draw_tests PRIVATE -fsanitize=address,undefined)

add_executable(frame_pacing_tests test_frame_pacing.cpp)
target_include_directories(frame_pacing_tests PRIVATE ../../src)
target_compile_options(frame_pacing_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(frame_pacing_tests PRIVATE -fsanitize=address,undefined)

add_executable(clip_plane_tests test_clip_plane.cpp)
target_include_directories(clip_plane_tests PRIVATE ../../src)
target_compile_options(clip_plane_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(clip_plane_tests PRIVATE -fsanitize=address,undefined)

add_executable(decal_depth_tests test_decal_depth.cpp ../../src/engine/renderer/fog_curve.cpp)
target_include_directories(decal_depth_tests PRIVATE ../../src)
target_compile_options(decal_depth_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(decal_depth_tests PRIVATE -fsanitize=address,undefined)
