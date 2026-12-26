cmake_minimum_required(VERSION 3.20)
project(setjmp_coroutine_test C)
# Coroutines made of setjmp / longjmp: the runtime's jump buffers and stack
# switch against guest code in the shape the lifter emits. Hosts without a
# stack switch (Windows, 32-bit) exit 77.
set(CMAKE_C_STANDARD 11)
add_subdirectory(../.. runtime)
add_executable(setjmp_coroutine_test test_main.c)
target_include_directories(setjmp_coroutine_test PRIVATE ../../templates/runtime ../../src/kernel ../../src)
target_link_libraries(setjmp_coroutine_test PRIVATE xboxrecomp)
if(WIN32)
    target_link_libraries(setjmp_coroutine_test PRIVATE winmm)
endif()
enable_testing()
add_test(NAME setjmp_coroutine COMMAND setjmp_coroutine_test)
set_tests_properties(setjmp_coroutine PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
