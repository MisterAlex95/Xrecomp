cmake_minimum_required(VERSION 3.20)
project(nv2a_raster_line_test C)
# The scanline rule (nv2a_raster_line.h) is pure; the second half runs the
# runtime's register poll thread and reads the register as a title does.
set(CMAKE_C_STANDARD 11)
add_subdirectory(../.. runtime)
add_executable(nv2a_raster_line_test test_main.c)
target_include_directories(nv2a_raster_line_test PRIVATE ../../src/kernel)
target_link_libraries(nv2a_raster_line_test PRIVATE xboxrecomp)
enable_testing()
add_test(NAME nv2a_raster_line_test
         COMMAND nv2a_raster_line_test
                 ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/conformance/test.xbe)
