cmake_minimum_required(VERSION 3.16)
project(effect_contract_tests LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_executable(fog_draw_tests test_fog_draw.cpp ${SRC}/visuals/fog_gate_visuals.cpp
    ${SRC}/visuals/fog_gate.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(fog_draw_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    ../renderer_gpu/gpu_spy ${SRC})
target_compile_options(fog_draw_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math
    -UNDEBUG -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(fog_draw_tests PRIVATE -fsanitize=address,undefined)
add_executable(fog_vertex_tests ../engine/test_fog_gate.cpp
    ${SRC}/visuals/fog_gate.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(fog_vertex_tests PRIVATE ${SRC})
add_executable(treasure_state_tests test_treasure_state.cpp
    ${SRC}/gameplay/progression/progression_state.cpp ${SRC}/gameplay/progression/asylum_events.cpp)
target_include_directories(treasure_state_tests PRIVATE ${SRC})
add_executable(surface_draw_tests test_surface_draw.cpp ${SRC}/visuals/surface_effects.cpp ${SRC}/visuals/contact_shadow.cpp
    ${SRC}/visuals/treasure_visuals.cpp ${SRC}/visuals/treasure_vertices.cpp
    ${SRC}/visuals/fog_gate_visuals.cpp ${SRC}/visuals/fog_gate.cpp
    ${SRC}/visuals/bomb_visuals.cpp ${SRC}/visuals/bomb_fx_file.cpp
    ${SRC}/visuals/water_file.cpp ${SRC}/visuals/map_effects_file.cpp ${SRC}/visuals/map_effects.cpp ${SRC}/visuals/strike_effects_file.cpp ${SRC}/visuals/strike_visuals.cpp
    ${SRC}/engine/renderer/fog_curve.cpp
    ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(surface_draw_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ../renderer_gpu/gpu_spy ${SRC})
foreach(target treasure_state_tests surface_draw_tests fog_vertex_tests)
    target_compile_options(${target} PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
        -ffunction-sections -fdata-sections -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
    target_link_options(${target} PRIVATE -Wl,--gc-sections -fsanitize=address,undefined)
endforeach()
add_executable(fog_map_tests test_fog_maps.cpp ${SRC}/visuals/fog_gate_visuals.cpp
    ${SRC}/visuals/fog_gate.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(fog_map_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ../renderer_gpu/gpu_spy ${SRC})
target_compile_options(fog_map_tests PRIVATE -O1 -g -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(fog_map_tests PRIVATE -fsanitize=address,undefined)
add_executable(strike_pool_tests test_strike_pool.cpp ${SRC}/visuals/strike_effects_file.cpp ${SRC}/engine/assets/scene_file.cpp)
target_include_directories(strike_pool_tests PRIVATE ${SRC})
target_compile_options(strike_pool_tests PRIVATE -O1 -g -Wall -Wextra -fno-fast-math -UNDEBUG
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(strike_pool_tests PRIVATE -fsanitize=address,undefined)
