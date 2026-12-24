cmake_minimum_required(VERSION 3.20)
project(nv2a_vk_backend_regression C)
enable_testing()
# The Vulkan back end (src/gpu/nv2a_vk.c) against the OpenGL one: the same scenes through both, the same pixels wanted,
# and no error from the Vulkan validation layer (synchronisation checks included). On Linux Mesa draws both on the CPU
# (llvmpipe, lavapipe). Exit 77 without a GL context or a Vulkan device; XBR_NEED_VULKAN=1 (CI) makes that a failure.
find_package(Threads REQUIRED)
set(GPU ../../src/gpu)
add_executable(nv2a-vk-backend-test nv2a_vk_backend_test.c
    ${GPU}/nv2a_gpu.c ${GPU}/nv2a_vk.c
    ${GPU}/nv2a_gl.c ${GPU}/nv2a_gl_context.c ${GPU}/nv2a_gl_scale.c ${GPU}/nv2a_gl_shader.c ${GPU}/nv2a_gl_vsh.c
    ../../consoles/n64/runtime/n64_vk_driver.c
    ../../src/platform/host_shader_progress.c ../../src/platform/host_measure.c ../../src/kernel/nv2a_combiner.c)
target_include_directories(nv2a-vk-backend-test PRIVATE ${GPU} ../../src/kernel ../../src ../../src/platform
    ../../third_party/parallel-rdp/vulkan-headers/include)
target_compile_options(nv2a-vk-backend-test PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(nv2a-vk-backend-test PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
if(APPLE)
    target_link_libraries(nv2a-vk-backend-test PRIVATE "-framework OpenGL" m)
elseif(ANDROID)
    target_link_libraries(nv2a-vk-backend-test PRIVATE GLESv3 EGL m)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(EPOXY REQUIRED epoxy)
    target_include_directories(nv2a-vk-backend-test PRIVATE ${EPOXY_INCLUDE_DIRS})
    target_link_libraries(nv2a-vk-backend-test PRIVATE ${EPOXY_LINK_LIBRARIES} m)
endif()
set(env "EGL_PLATFORM=surfaceless;RECOMP_GPU_VK_VALIDATE=1")
function(vk_test name)                  # name, then the variables of this run
    add_test(NAME ${name} COMMAND nv2a-vk-backend-test)
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${env};${ARGN}")
endfunction()
vk_test(nv2a-vk-scenes)
vk_test(nv2a-vk-scenes-2x RECOMP_GPU_SCALE=2)
vk_test(nv2a-vk-scenes-sync RECOMP_GPU_PRESENT=sync)
# host: OpenGL hands its frames over the way Vulkan does.
vk_test(nv2a-vk-window TEST_WINDOW=1 RECOMP_GPU_PRESENT=host)
vk_test(nv2a-vk-window-2x TEST_WINDOW=1 RECOMP_GPU_SCALE=2)
# OpenGL takes over: no Vulkan driver at the start, and a device lost between two frames.
vk_test(nv2a-vk-none TEST_CASE=none VK_DRIVER_FILES=/nonexistent.json VK_ICD_FILENAMES=/nonexistent.json)
vk_test(nv2a-vk-lost TEST_CASE=lost)
