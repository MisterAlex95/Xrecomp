# The Vulkan layer any console's renderer can stand on (docs/technical/vulkan-layer.md): host_vk, with the device
# (host_vk_dev), what is kept on disk (host_vk_store), GLSL to SPIR-V (host_vk_glsl), the pipelines (host_vk_maker) and the
# way a finished frame reaches an OpenGL window (host_vk_share).
# Needs C++ (glslang). Only the vendored Vulkan headers: libvulkan is opened at run time, and a player's own driver the
# way the N64's Vulkan RDP does (n64_vk_driver.c).
if(NOT TARGET host_vk)
    get_filename_component(_host_vk_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
    find_package(Threads REQUIRED)
    if(NOT TARGET glslang_spv)
        add_subdirectory(${_host_vk_root}/third_party/glslang ${CMAKE_BINARY_DIR}/glslang_spv)
    endif()
    include(${_host_vk_root}/src/platform/host_shader_progress.cmake)
    add_library(host_vk STATIC
        ${CMAKE_CURRENT_LIST_DIR}/host_vk_dev.c
        ${CMAKE_CURRENT_LIST_DIR}/host_vk_glsl.cpp
        ${CMAKE_CURRENT_LIST_DIR}/host_vk_maker.c
        ${CMAKE_CURRENT_LIST_DIR}/host_vk_sets.c
        ${CMAKE_CURRENT_LIST_DIR}/host_vk_share.c
        ${CMAKE_CURRENT_LIST_DIR}/host_vk_store.c
        ${_host_vk_root}/consoles/n64/runtime/n64_vk_driver.c)
    target_include_directories(host_vk PUBLIC ${_host_vk_root}/src
        ${_host_vk_root}/third_party/parallel-rdp/vulkan-headers/include)
    target_link_libraries(host_vk PUBLIC host_shader_progress glslang_spv Threads::Threads ${CMAKE_DL_LIBS})
    set_target_properties(host_vk PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(NOT MSVC)
        target_compile_options(host_vk PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -Wno-unused-parameter> -O2)
    endif()
endif()
