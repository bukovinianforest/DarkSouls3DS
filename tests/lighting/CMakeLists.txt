cmake_minimum_required(VERSION 3.13)
# Host checks of the source-lighting module (src/lighting + the renderer's fog curve) under
# AddressSanitizer + UndefinedBehaviorSanitizer. Run via scripts/test_lighting.sh.
project(DarkSouls3DS_lighting_tests CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
set(LIGHTING_SOURCES
    ${SRC}/lighting/lighting_file.cpp
    ${SRC}/lighting/lighting_sampler.cpp
    ${SRC}/lighting/lighting_system.cpp
    ${SRC}/engine/renderer/fog_curve.cpp
    ${SRC}/engine/assets/scene_file.cpp
    ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/lighting/preview/lighting_views.cpp)

add_executable(lighting_tests test_lighting.cpp ${LIGHTING_SOURCES})
target_include_directories(lighting_tests PRIVATE ${SRC} ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(lighting_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(lighting_tests PRIVATE -fsanitize=address,undefined)
add_executable(world_lighting_tests test_world_lighting.cpp ${LIGHTING_SOURCES})
target_include_directories(world_lighting_tests PRIVATE ${SRC} ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(world_lighting_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(world_lighting_tests PRIVATE -fsanitize=address,undefined)

add_executable(fog_depth_tests test_fog_depth.cpp ${SRC}/engine/renderer/fog_curve.cpp)
target_include_directories(fog_depth_tests PRIVATE ${SRC})
target_compile_options(fog_depth_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(fog_depth_tests PRIVATE -fsanitize=address,undefined)

# CPU cost on the PC (no sanitizers, -O2 -ffast-math like the 3DS build): scripts/test_lighting.sh --bench
add_executable(lighting_bench bench_lighting.cpp ${LIGHTING_SOURCES})
target_include_directories(lighting_bench PRIVATE ${SRC} ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(lighting_bench PRIVATE -Wall -Wextra -O2 -ffast-math)
