cmake_minimum_required(VERSION 3.13)
project(DarkSouls3DS_ui_tests CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
set(UI_SOURCES
    ${SRC}/ui/dashboard_view.cpp
    ${SRC}/ui/equipment_view.cpp
    ${SRC}/ui/hud_view.cpp
    ${SRC}/ui/inventory_view.cpp
    ${SRC}/ui/status_view.cpp
    ${SRC}/ui/ui_catalog.cpp
    ${SRC}/ui/ui_draw_list.cpp
    ${SRC}/ui/ui_gameplay_adapter.cpp
    ${SRC}/ui/ui_icons.cpp
    ${SRC}/ui/ui_input.cpp
    ${SRC}/ui/ui_original_views.cpp
    ${SRC}/ui/ui_skin.cpp
    ${SRC}/ui/ui_system.cpp
    ${SRC}/ui/ui_view_common.cpp
    ${SRC}/ui/demo/ui_demo_data.cpp
    ${SRC}/gameplay/progression/progression_state.cpp
    ${SRC}/gameplay/progression/asylum_events.cpp
    ${SRC}/gameplay/progression/oscar_dialogue.cpp)

add_executable(ui_tests test_ui.cpp ${UI_SOURCES})
target_include_directories(ui_tests PRIVATE ${SRC})
target_compile_options(ui_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(ui_tests PRIVATE -fsanitize=address,undefined)

add_executable(exit_menu_tests test_exit_menu.cpp ${UI_SOURCES})
target_include_directories(exit_menu_tests PRIVATE ${SRC})
target_compile_options(exit_menu_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(exit_menu_tests PRIVATE -fsanitize=address,undefined)

# The original-UI skin (DSU1) and views; DS_UI_SKIN=<ui_original.dsu> adds the real skin's checks.
add_executable(ui_skin_tests test_ui_skin.cpp ${UI_SOURCES})
target_include_directories(ui_skin_tests PRIVATE ${SRC})
target_compile_options(ui_skin_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(ui_skin_tests PRIVATE -fsanitize=address,undefined)

# CPU cost of the UI on the PC (no sanitizers, -O2 like the 3DS build): scripts/test_ui.sh --bench
add_executable(ui_bench bench_ui.cpp ${UI_SOURCES})
target_include_directories(ui_bench PRIVATE ${SRC})
target_compile_options(ui_bench PRIVATE -Wall -Wextra -O2 -fno-fast-math)

add_executable(title_tests test_title_screen.cpp ${UI_SOURCES}
    ${SRC}/ui/title_screen.cpp ${SRC}/app/input_devices.cpp ${SRC}/gameplay/progression/save_location.cpp
    ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/audio/audio_system.cpp)
target_include_directories(title_tests PRIVATE ${SRC})
target_compile_options(title_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(title_tests PRIVATE -fsanitize=address,undefined)

add_executable(character_creation_tests test_character_creation.cpp ${UI_SOURCES}
    ${SRC}/ui/character_creator.cpp ${SRC}/gameplay/progression/save_location.cpp
    ${SRC}/engine/assets/scene_file.cpp ${SRC}/engine/anim/character.cpp
    ${SRC}/engine/anim/animation.cpp ${SRC}/engine/anim/pose.cpp)
target_include_directories(character_creation_tests PRIVATE ${SRC})
target_compile_options(character_creation_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(character_creation_tests PRIVATE -fsanitize=address,undefined)

add_executable(credits_roll_tests test_credits_roll.cpp ${SRC}/ui/credits_roll.cpp)
target_include_directories(credits_roll_tests PRIVATE ${SRC})
target_compile_options(credits_roll_tests PRIVATE -Wall -Wextra -O1 -g -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(credits_roll_tests PRIVATE -fsanitize=address,undefined)
