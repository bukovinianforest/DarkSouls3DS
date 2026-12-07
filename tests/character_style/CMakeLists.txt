cmake_minimum_required(VERSION 3.13)
project(CharacterStyleChecks CXX)
set(CMAKE_CXX_STANDARD 17)
add_executable(character_style_check test_character_style.cpp
    ../../src/engine/assets/scene_file.cpp ../../src/engine/anim/character.cpp)
target_include_directories(character_style_check PRIVATE ../../src)
target_compile_options(character_style_check PRIVATE -Wall -Wextra -O1 -g
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
target_link_options(character_style_check PRIVATE -fsanitize=address,undefined)
