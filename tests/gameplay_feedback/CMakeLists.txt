cmake_minimum_required(VERSION 3.13)
project(GameplayFeedback CXX)
set(CMAKE_CXX_STANDARD 17)
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_executable(gameplay_feedback_tests test_feedback.cpp ../engine/test_audio.cpp
    ${SRC}/gameplay/ai/hollow_ai.cpp ${SRC}/gameplay/combat/npc_attack.cpp
    ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/audio/audio_system.cpp ${SRC}/engine/audio/ambience_system.cpp ${SRC}/engine/audio/sound_places.cpp
    ${SRC}/engine/audio/sample_cache.cpp)
target_include_directories(gameplay_feedback_tests PRIVATE ${SRC})
target_compile_options(gameplay_feedback_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(gameplay_feedback_tests PRIVATE -fsanitize=address,undefined)

add_executable(combat_contact_tests test_contacts.cpp
    ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/collision/collision_world.cpp
    ${SRC}/engine/collision/collision_query.cpp ${SRC}/engine/combat/combat_world.cpp
    ${SRC}/gameplay/core/world_collision.cpp ${SRC}/gameplay/character/character_controller.cpp
    ${SRC}/gameplay/ai/hollow_ai.cpp ${SRC}/gameplay/combat/npc_attack.cpp)
target_include_directories(combat_contact_tests PRIVATE ${SRC})
target_compile_options(combat_contact_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(combat_contact_tests PRIVATE -fsanitize=address,undefined)
