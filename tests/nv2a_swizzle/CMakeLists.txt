cmake_minimum_required(VERSION 3.20)
project(nv2a_swizzle_test C)
# d3d8_swizzle.h and nv2a_rt.h against the plain definition, a pixel at a time: header-only, no runtime.
set(CMAKE_C_STANDARD 11)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)               # `nv2a_swizzle_test time` prints speeds
endif()
add_executable(nv2a_swizzle_test test_main.c)
target_include_directories(nv2a_swizzle_test PRIVATE ../../src ../../src/kernel ../../src/gpu)
enable_testing()
add_test(NAME nv2a_swizzle_test COMMAND nv2a_swizzle_test)
