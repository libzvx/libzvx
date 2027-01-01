cmake_minimum_required(VERSION 3.16)
project(libzvx VERSION 0.100.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra)

# libzvx — the codec library
add_library(zvx
  src/zvx.c
  src/codec.c
  src/codec2.c
  src/codec3.c
  src/codec4.c
  src/codec5.c
  src/codec6.c
  src/codec7.c
  src/codec8.c
  src/codec9.c
  src/codec10.c
  src/codec11.c
  src/codec12.c
  src/codec13.c
  src/codec14.c
  src/codec15.c
  src/codec16.c
  src/codec17.c
  src/codec18.c
  src/codec19.c
  src/codec20.c
  src/codec21.c
  src/codec22.c
  src/codec23.c
  src/codec24.c
  src/codec25.c
  src/audio.c
  src/rans.c
  src/index.c
)

find_package(Threads REQUIRED)
target_link_libraries(zvx PRIVATE Threads::Threads m)
target_include_directories(zvx PUBLIC include)

# CLI tools
add_executable(zvxenc tools/zvxenc.c)
target_link_libraries(zvxenc PRIVATE zvx)

add_executable(zvxdec tools/zvxdec.c)
target_link_libraries(zvxdec PRIVATE zvx)

add_executable(zvxinfo tools/zvxinfo.c)
target_link_libraries(zvxinfo PRIVATE zvx)

# Tests
enable_testing()
add_executable(test_roundtrip tests/test_roundtrip.c)
target_link_libraries(test_roundtrip PRIVATE zvx)
target_include_directories(test_roundtrip PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
add_test(NAME roundtrip COMMAND test_roundtrip)
add_executable(test_index tests/test_index.c)
target_link_libraries(test_index PRIVATE zvx)
add_test(NAME index COMMAND test_index)
add_test(NAME cli_roundtrip
  COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_roundtrip.sh
          $<TARGET_FILE:zvxenc> $<TARGET_FILE:zvxdec> $<TARGET_FILE:zvxinfo>)
add_test(NAME threads_determinism
  COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/thread_determinism.sh
          $<TARGET_FILE:zvxenc> $<TARGET_FILE:zvxdec>)

# Benchmark smoke test (tiny clip, ZVX vs FFV1, bit-exact check) —
# only when ffmpeg is available.
find_program(FFMPEG_EXECUTABLE ffmpeg)
if(FFMPEG_EXECUTABLE)
  add_test(NAME bench_smoke
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/bench/run_bench.py --smoke
            --zvxenc $<TARGET_FILE:zvxenc>
            --zvxdec $<TARGET_FILE:zvxdec>)
endif()
