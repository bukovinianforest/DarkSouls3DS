cmake_minimum_required(VERSION 3.13)
project(stereo_view_tests CXX)
add_executable(stereo_view_tests test_stereo_view.cpp)
target_compile_features(stereo_view_tests PRIVATE cxx_std_17)
target_include_directories(stereo_view_tests PRIVATE ../../src)
target_compile_options(stereo_view_tests PRIVATE -Wall -Wextra -UNDEBUG -fno-fast-math
    -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(stereo_view_tests PRIVATE -fsanitize=address,undefined)
