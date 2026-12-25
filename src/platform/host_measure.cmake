# host_measure: what the Benchmark compares and counts (host_measure.h): optimisations a run can turn off, CPU time by
# thread role, the renderer's totals. libc only; linked by xbr_host_core, the Xbox kernel's platform and src/gpu.
if(NOT TARGET host_measure)
    find_package(Threads REQUIRED)
    add_library(host_measure STATIC ${CMAKE_CURRENT_LIST_DIR}/host_measure.c)
    target_include_directories(host_measure PUBLIC ${CMAKE_CURRENT_LIST_DIR})
    target_link_libraries(host_measure PUBLIC Threads::Threads)
    if(NOT MSVC)
        target_compile_options(host_measure PRIVATE -Wall -Wextra)
    endif()
    set_target_properties(host_measure PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()
