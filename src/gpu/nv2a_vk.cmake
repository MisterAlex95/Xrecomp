# The Vulkan render back end's sources, for xbox_gpu and for the tests that build it alone. Needs C++ (glslang). Only the
# vendored Vulkan headers: libvulkan is opened at run time, and a player's own driver the way the N64's Vulkan RDP does
# (n64_vk_driver.c).
get_filename_component(_nv2a_vk_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(NV2A_VK_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/nv2a_vk.c
    ${CMAKE_CURRENT_LIST_DIR}/nv2a_vk_dev.c
    ${CMAKE_CURRENT_LIST_DIR}/nv2a_vk_geom.c
    ${CMAKE_CURRENT_LIST_DIR}/nv2a_vk_glsl.cpp
    ${CMAKE_CURRENT_LIST_DIR}/nv2a_vk_pipe.c
    ${CMAKE_CURRENT_LIST_DIR}/nv2a_vk_store.c
    ${CMAKE_CURRENT_LIST_DIR}/nv2a_vk_tex.c
    ${_nv2a_vk_root}/consoles/n64/runtime/n64_vk_driver.c)
set(NV2A_VK_INCLUDES ${_nv2a_vk_root}/third_party/parallel-rdp/vulkan-headers/include)
if(NOT TARGET glslang_spv)
    add_subdirectory(${_nv2a_vk_root}/third_party/glslang ${CMAKE_BINARY_DIR}/glslang_spv)
endif()
