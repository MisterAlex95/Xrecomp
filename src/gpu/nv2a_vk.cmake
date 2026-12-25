# The Vulkan render back end's sources, for xbox_gpu and for the tests that build it alone; they link host_vk, the layer
# under it that any console may use.
include(${CMAKE_CURRENT_LIST_DIR}/../vk/host_vk.cmake)
set(NV2A_VK_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/nv2a_vk.c
    ${CMAKE_CURRENT_LIST_DIR}/nv2a_vk_geom.c
    ${CMAKE_CURRENT_LIST_DIR}/nv2a_vk_pipe.c
    ${CMAKE_CURRENT_LIST_DIR}/nv2a_vk_tex.c)
