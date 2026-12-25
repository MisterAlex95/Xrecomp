cmake_minimum_required(VERSION 3.20)
project(host_vk_regression C CXX)
enable_testing()
# The Vulkan layer (src/vk) alone, as another console's renderer would use it: nothing of the Xbox is linked. Exit 77
# without a Vulkan device; XBR_NEED_VULKAN=1 (CI) makes that a failure.
include(../../src/vk/host_vk.cmake)
add_executable(host-vk-test host_vk_test.c)
target_compile_options(host-vk-test PRIVATE -Wall -Wextra)
target_link_libraries(host-vk-test PRIVATE host_vk)
foreach(async 1 0)
    add_test(NAME host-vk-async-${async} COMMAND host-vk-test ${CMAKE_BINARY_DIR}/kept-${async})
    set_tests_properties(host-vk-async-${async} PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT
        "RECOMP_GPU_VK_VALIDATE=1;RECOMP_GPU_ASYNC_SHADERS=${async};RECOMP_GPU_SHADER_WAIT_MS=60000")
endforeach()
