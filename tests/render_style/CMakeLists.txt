cmake_minimum_required(VERSION 3.13)
project(RenderStyleTests CXX)
set(CMAKE_CXX_STANDARD 17)
add_executable(screen_dither_call_tests test_screen_dither_calls.cpp ../../src/engine/renderer/screen_dither_3ds.cpp)
target_include_directories(screen_dither_call_tests PRIVATE mock_gpu ../../src)
target_compile_options(screen_dither_call_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(screen_dither_call_tests PRIVATE -fsanitize=address,undefined)

add_executable(source_tone_sample_tests test_source_tone_sample.cpp ../../src/engine/renderer/screen_dither_3ds.cpp)
target_include_directories(source_tone_sample_tests PRIVATE mock_gpu ../../src)
target_compile_options(source_tone_sample_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(source_tone_sample_tests PRIVATE -fsanitize=address,undefined)

add_executable(tone_precision_tests test_tone_precision.cpp ../../src/engine/renderer/screen_dither_3ds.cpp)
target_include_directories(tone_precision_tests PRIVATE mock_gpu ../../src)
target_compile_options(tone_precision_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(tone_precision_tests PRIVATE -fsanitize=address,undefined)

# PicaScale: config/mapping/controller contracts, the GPU pass against mock_gpu, PicaSharpen arithmetic.
set(PICASCALE_SOURCES ../../src/engine/renderer/picascale/picascale_3ds.cpp
    ../../src/engine/renderer/picascale/picascale_config.cpp
    ../../src/engine/renderer/picascale/dynamic_resolution.cpp ../../src/engine/renderer/screen_dither_3ds.cpp)
add_executable(picascale_tests test_picascale.cpp ${PICASCALE_SOURCES})
target_include_directories(picascale_tests PRIVATE mock_gpu ../../src .)
target_compile_options(picascale_tests PRIVATE -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(picascale_tests PRIVATE -fsanitize=address,undefined)
# HOST synthetic image/metrics generator for docs/renderer/PICASCALE_BENCHMARK.md (not run by run_tests.sh).
add_executable(picascale_synthetic picascale_synthetic.cpp ${PICASCALE_SOURCES})
target_include_directories(picascale_synthetic PRIVATE mock_gpu ../../src .)
target_compile_options(picascale_synthetic PRIVATE -Wall -Wextra -O2)
