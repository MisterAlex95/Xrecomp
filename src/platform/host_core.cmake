# The console-agnostic core of the host layer (src/platform/HOST_LAYER.md, XBA-145): libc / pthreads only, no SDL
# and no Xbox source. Included by src/platform/CMakeLists.txt (the Xbox runtime) and by src/host/CMakeLists.txt
# (xbr_host, what every console runtime links), so either can be configured alone; the guard keeps one definition.
#   recomp_exit_hook  work to run when a window ends the process with ExitProcess (recomp_exit_hook.h)
#   host_time         the monotonic clock and the timer thread's sleep (host_time.h)
#   recomp_cfg        RECOMP_* options from recomp.cfg on hosts without a shell (recomp_cfg.h)
#   host_cpus         run on the fast cores of a big.LITTLE host (host_cpus.h)
#   host_perf_hint    a console runtime's frame loop as an Android performance hint session (host_perf_hint.h),
#                     POSIX; libandroid's ADPF looked up at run time, a no-op elsewhere
#   host_shader_progress  the shader compile counter the window's badge shows (host_shader_progress.h, XBA-314)
#   host_perf_line    the performance line every console logs every 10 s and at exit, and the overlay's live
#                     figures (host_perf_line.h, XBA-243), POSIX
#   host_measure      optimisations a run can turn off, CPU time by thread role, the renderer's totals
#                     (host_measure.h), for the Benchmark
#   recomp_storage    a title's data and save directories on a host without a shell (recomp_storage.h), POSIX
#   xbr_host_core     the log pump (android_log.c), the app lifecycle (recomp_lifecycle.c), the quit path
#                     (recomp_quit.c), the consoles' save states / fast-forward (recomp_states.c, XBA-182) and
#                     hotkeys (recomp_hotkeys.c, XBA-190), rewind (recomp_rewind.c, XBA-194), the frame loop's
#                     controls (recomp_play.c, XBA-274), cheats
#                     (recomp_cheats.c, XBA-197),
#                     POSIX; links the first four, host_perf_hint and host_perf_line (xbr_host adds recomp_storage)
if(NOT TARGET host_time)
    get_filename_component(_xbr_core_src "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

    add_library(recomp_exit_hook STATIC ${CMAKE_CURRENT_LIST_DIR}/recomp_exit_hook.c)
    target_include_directories(recomp_exit_hook PUBLIC ${CMAKE_CURRENT_LIST_DIR})

    add_library(host_time STATIC ${CMAKE_CURRENT_LIST_DIR}/host_time.c)
    target_include_directories(host_time PUBLIC ${_xbr_core_src} ${CMAKE_CURRENT_LIST_DIR})

    add_library(recomp_cfg STATIC ${CMAKE_CURRENT_LIST_DIR}/recomp_cfg.c)
    target_include_directories(recomp_cfg PUBLIC ${CMAKE_CURRENT_LIST_DIR})

    add_library(host_cpus STATIC ${CMAKE_CURRENT_LIST_DIR}/host_cpus.c)
    target_include_directories(host_cpus PUBLIC ${CMAKE_CURRENT_LIST_DIR})

    # XBA-278: the POSIX parts build on Windows too (the console runtimes there), with xbr_posix_win32: the few POSIX
    # calls they use, force-included, and a dlfcn.h over LoadLibrary (src/platform/win32_posix), when a console
    # runtime is asked for (-DXBR_CONSOLE_GBA=ON ...): the Xbox Windows build (MSVC too) defines none of them.
    if(WIN32 AND NOT TARGET xbr_posix_win32 AND (XBR_CONSOLE_GBA OR XBR_CONSOLE_PS1 OR XBR_CONSOLE_N64 OR XBR_CONSOLE_GC))
        add_library(xbr_posix_win32 INTERFACE)
        target_include_directories(xbr_posix_win32 INTERFACE ${CMAKE_CURRENT_LIST_DIR}/win32_posix)
        set(_xbr_posix_h ${CMAKE_CURRENT_LIST_DIR}/win32_posix/xbr_posix_win32.h)
        # clock_gettime and the pthreads: MinGW-w64's winpthreads (MSVC has neither: build with MinGW-w64).
        target_link_libraries(xbr_posix_win32 INTERFACE "$<$<NOT:$<C_COMPILER_ID:MSVC>>:pthread>")
        target_compile_options(xbr_posix_win32 INTERFACE
            "$<$<C_COMPILER_ID:MSVC>:/FI${_xbr_posix_h}>" "$<$<NOT:$<C_COMPILER_ID:MSVC>>:SHELL:-include ${_xbr_posix_h}>")
    endif()
    if(NOT WIN32 OR XBR_CONSOLE_GBA OR XBR_CONSOLE_PS1 OR XBR_CONSOLE_N64 OR XBR_CONSOLE_GC)
        find_package(Threads REQUIRED)
        add_library(host_perf_hint STATIC ${CMAKE_CURRENT_LIST_DIR}/host_perf_hint.c)
        target_include_directories(host_perf_hint PUBLIC ${CMAKE_CURRENT_LIST_DIR})
        target_link_libraries(host_perf_hint PUBLIC host_cpus Threads::Threads ${CMAKE_DL_LIBS})
        target_compile_options(host_perf_hint PRIVATE -Wall -Wextra)
        set_target_properties(host_perf_hint PROPERTIES POSITION_INDEPENDENT_CODE ON)

        include(${CMAKE_CURRENT_LIST_DIR}/host_shader_progress.cmake)
        include(${CMAKE_CURRENT_LIST_DIR}/host_measure.cmake)

        add_library(host_perf_line STATIC ${CMAKE_CURRENT_LIST_DIR}/host_perf_line.c)
        target_include_directories(host_perf_line PUBLIC ${CMAKE_CURRENT_LIST_DIR})
        target_link_libraries(host_perf_line PUBLIC Threads::Threads)
        target_compile_options(host_perf_line PRIVATE -Wall -Wextra)
        set_target_properties(host_perf_line PROPERTIES POSITION_INDEPENDENT_CODE ON)

        # POSIX hosts (dirent); the Android app shell links it.
        add_library(recomp_storage STATIC ${CMAKE_CURRENT_LIST_DIR}/recomp_storage.c)
        target_include_directories(recomp_storage PUBLIC ${CMAKE_CURRENT_LIST_DIR})

        # The three were part of `platform` (next to win32_compat.c) until XBA-145; platform links this now.
        add_library(xbr_host_core STATIC
            ${CMAKE_CURRENT_LIST_DIR}/android_log.c
            ${CMAKE_CURRENT_LIST_DIR}/recomp_lifecycle.c
            ${CMAKE_CURRENT_LIST_DIR}/recomp_quit.c
            ${CMAKE_CURRENT_LIST_DIR}/recomp_states.c
            ${CMAKE_CURRENT_LIST_DIR}/recomp_hotkeys.c
            ${CMAKE_CURRENT_LIST_DIR}/recomp_rewind.c
            ${CMAKE_CURRENT_LIST_DIR}/recomp_play.c
            ${CMAKE_CURRENT_LIST_DIR}/recomp_cheats.c)
        target_include_directories(xbr_host_core PUBLIC ${_xbr_core_src} ${CMAKE_CURRENT_LIST_DIR})
        find_package(Threads REQUIRED)
        target_link_libraries(xbr_host_core PUBLIC Threads::Threads recomp_exit_hook host_time recomp_cfg host_cpus
                              host_perf_hint host_perf_line host_shader_progress host_measure)
        if(NOT APPLE)
            target_link_libraries(xbr_host_core PUBLIC m)   # libSystem has libm on macOS
        endif()
        if(ANDROID)
            target_link_libraries(xbr_host_core PUBLIC log)   # android_log.c: stdout / stderr -> logcat
        endif()
        target_compile_options(xbr_host_core PRIVATE -Wall -Wextra -Wno-unused-parameter -O2)
        if(WIN32)
            foreach(_t host_perf_hint host_perf_line host_shader_progress recomp_storage xbr_host_core)
                target_link_libraries(${_t} PUBLIC xbr_posix_win32)
            endforeach()
        endif()
    endif()
endif()
