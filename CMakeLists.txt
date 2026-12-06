cmake_minimum_required(VERSION 3.16)
project(libzvx VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra)

# libzvx — the codec library
add_library(zvx
  src/zvx.c
)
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
add_test(NAME roundtrip COMMAND test_roundtrip)
