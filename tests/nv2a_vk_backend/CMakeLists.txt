cmake_minimum_required(VERSION 3.20)
project(nv2a_vk_backend_regression C CXX)
enable_testing()
# The Vulkan back end (src/gpu/nv2a_vk.c) against the OpenGL one: the same scenes through both, the same pixels wanted,
# and no error from the Vulkan validation layer (synchronisation checks included). On Linux Mesa draws both on the CPU
# (llvmpipe, lavapipe). Exit 77 without a GL context or a Vulkan device; XBR_NEED_VULKAN=1 (CI) makes that a failure.
find_package(Threads REQUIRED)
set(GPU ../../src/gpu)
include(${GPU}/nv2a_vk.cmake)
# (The test includes host_vk_dev.c: host_vk's own copy is then left out of the link.)
set(KERNEL ../../src/kernel)
# The executor decodes the textures; the back ends register with the test, not with it.
set_source_files_properties(${KERNEL}/nv2a_pb_exec.c PROPERTIES COMPILE_DEFINITIONS
    "nv2a_backend_register=exec_backend_register;nv2a_backend_register_with_present=exec_backend_register_with_present")
add_executable(nv2a-vk-backend-test nv2a_vk_backend_test.c ${NV2A_VK_SOURCES}
    ${GPU}/nv2a_gpu.c
    ${GPU}/nv2a_gl.c ${GPU}/nv2a_gl_context.c ${GPU}/nv2a_gl_scale.c ${GPU}/nv2a_gl_shader.c ${GPU}/nv2a_gl_vsh.c
    ../../src/platform/host_measure.c ../../src/platform/host_cpus.c
    ${KERNEL}/nv2a_pb_exec.c ${KERNEL}/guest_clock.c ${KERNEL}/nv2a_coverage.c ${KERNEL}/recomp_status.c
    ${KERNEL}/recomp_discovery.c ${KERNEL}/nv2a_vsh_interp.c ${KERNEL}/nv2a_combiner.c ${KERNEL}/nv2a_flip_hold.c)
target_compile_definitions(nv2a-vk-backend-test PRIVATE XBR_NV2A_VULKAN=1)
target_include_directories(nv2a-vk-backend-test PRIVATE ${GPU} ../../src/kernel ../../src ../../src/platform)
target_compile_options(nv2a-vk-backend-test PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -Wno-unused-parameter>)
target_link_libraries(nv2a-vk-backend-test PRIVATE Threads::Threads ${CMAKE_DL_LIBS} host_vk)
if(APPLE)
    target_link_libraries(nv2a-vk-backend-test PRIVATE "-framework OpenGL" m)
elseif(ANDROID)
    target_link_libraries(nv2a-vk-backend-test PRIVATE GLESv3 EGL m)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(EPOXY REQUIRED epoxy)
    target_include_directories(nv2a-vk-backend-test PRIVATE ${EPOXY_INCLUDE_DIRS})
    target_link_libraries(nv2a-vk-backend-test PRIVATE ${EPOXY_LINK_LIBRARIES} m)
    # OpenGL as Android runs it: GLES 3.0 blends cube map faces into one another at their edges, as Vulkan does and
    # desktop GL does not.
    target_compile_definitions(nv2a-vk-backend-test PRIVATE NV2A_GL_FORCE_ES=1)
endif()
set(env "EGL_PLATFORM=surfaceless;MESA_GLES_VERSION_OVERRIDE=3.0;RECOMP_GPU_ASYNC_SHADERS=0;RECOMP_GPU_VK_VALIDATE=1")
function(vk_test name)                  # name, then the variables of this run
    add_test(NAME ${name} COMMAND nv2a-vk-backend-test)
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${env};${ARGN}")
endfunction()
# Clears and surfaces (scenes 0-8), and render targets and rewritten textures, each way a frame is handed over.
vk_test(nv2a-vk-clears TEST_SCENE=0-8)
vk_test(nv2a-vk-clears-2x TEST_SCENE=0-8 RECOMP_GPU_SCALE=2)
vk_test(nv2a-vk-sync TEST_SCENE=0-9,17 RECOMP_GPU_PRESENT=sync)
# host: OpenGL hands its frames over the way Vulkan does.
vk_test(nv2a-vk-window TEST_SCENE=0-9 TEST_WINDOW=1 RECOMP_GPU_PRESENT=host)
vk_test(nv2a-vk-window-2x TEST_SCENE=0-9,17 TEST_WINDOW=1 RECOMP_GPU_SCALE=2)
if(NOT APPLE AND NOT ANDROID)           # as images its OpenGL context draws (host_vk_share.h); in 3.0 Mesa does not
                                        # say which driver it is, and the two must be the same
    vk_test(nv2a-vk-images TEST_SCENE=0-9,17 TEST_WINDOW=images MESA_GLES_VERSION_OVERRIDE=3.2)
    vk_test(nv2a-vk-images-2x TEST_SCENE=0-9 TEST_WINDOW=images MESA_GLES_VERSION_OVERRIDE=3.2
            RECOMP_GPU_SCALE=2)
endif()
# Batches: a shader each or nearly, so they take the time of compiling them twice.
vk_test(nv2a-vk-state TEST_SCENE=9-11)
vk_test(nv2a-vk-textures TEST_SCENE=12)
vk_test(nv2a-vk-mips TEST_SCENE=13)
vk_test(nv2a-vk-combiners TEST_SCENE=14,16)
vk_test(nv2a-vk-modes TEST_SCENE=15)
vk_test(nv2a-vk-targets TEST_SCENE=17-18)
vk_test(nv2a-vk-rewritten TEST_SCENE=19)
vk_test(nv2a-vk-programs TEST_SCENE=20)
vk_test(nv2a-vk-fixed TEST_SCENE=21)
vk_test(nv2a-vk-visible TEST_SCENE=22)
vk_test(nv2a-vk-cube TEST_SCENE=23)
vk_test(nv2a-vk-cube-2x TEST_SCENE=23 RECOMP_GPU_SCALE=2)
# Small targets drawn while a frame is half done, ahead of it and in its place.
vk_test(nv2a-vk-aside TEST_SCENE=24)
vk_test(nv2a-vk-aside-2x TEST_SCENE=24 RECOMP_GPU_SCALE=2)
vk_test(nv2a-vk-aside-off TEST_SCENE=24 RECOMP_GPU_VK_SIDE=0)
# The comparison itself: white pictures from Vulkan, then from both, are refused in every scene.
vk_test(nv2a-vk-blank-one TEST_SCENE=0-8,17-19,22 TEST_BLANK=1)
vk_test(nv2a-vk-blank-both TEST_SCENE=0-8,17-19,22 TEST_BLANK=2)
# OpenGL takes over: no Vulkan driver at the start, and a device lost between two frames.
vk_test(nv2a-vk-none TEST_CASE=none VK_DRIVER_FILES=/nonexistent.json VK_ICD_FILENAMES=/nonexistent.json)
vk_test(nv2a-vk-lost TEST_CASE=lost)
# GPU memory that runs out: everything is made again, and after a few times OpenGL takes over.
vk_test(nv2a-vk-short TEST_CASE=short RECOMP_GPU_VK_VALIDATE=1)
# A driver the player chose (host_vk_open): one that works, one that does not and one that cannot be opened, the last two
# ending on the system's; the same pixels, and what the app reads afterwards (<id>.status).
if(NOT APPLE AND NOT ANDROID)
    add_library(player_driver MODULE player_driver.c)
    set_target_properties(player_driver PROPERTIES PREFIX "" OUTPUT_NAME libxba_vkdriver SUFFIX ".so"
                          LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/player_driver)
    target_link_libraries(player_driver PRIVATE ${CMAKE_DL_LIBS})
    add_dependencies(nv2a-vk-backend-test player_driver)
    function(driver_test name id status)
        set(dir ${CMAKE_CURRENT_BINARY_DIR}/${name}/vk_drivers/${id})  # its own: they run at the same time
        file(WRITE ${dir}/vulkan.test.so "")
        vk_test(${name} TEST_SCENE=0-3 RECOMP_VK_DRIVER_DIR=${dir} TEST_DRIVER=${id} TEST_DRIVER_STATUS=${status}
                LD_LIBRARY_PATH=${CMAKE_CURRENT_BINARY_DIR}/player_driver ${ARGN})
    endfunction()
    driver_test(nv2a-vk-driver works ok RECOMP_VK_DRIVER_LIB=vulkan.test.so)
    driver_test(nv2a-vk-driver-useless useless unsupported RECOMP_VK_DRIVER_LIB=vulkan.test.so)
    driver_test(nv2a-vk-driver-missing missing open_failed RECOMP_VK_DRIVER_LIB=vulkan.gone.so)
endif()
# Shaders and pipelines kept on disk and made by the worker.
vk_test(nv2a-vk-kept TEST_CASE=kept)
# Compare's change of renderer between two frames.
vk_test(nv2a-vk-switch TEST_CASE=switch)
