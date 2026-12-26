cmake_minimum_required(VERSION 3.20)
project(nv2a_ffp_backend_regression C)
enable_testing()
set(NV2A_BACKEND_TEST_SOURCES
    ../../src/kernel/nv2a_pb_exec.c
    ../../src/kernel/guest_clock.c
    ../../src/kernel/nv2a_coverage.c
    ../../src/kernel/recomp_status.c
    ../../src/kernel/recomp_discovery.c
    ../../src/platform/host_cpus.c
    ../../src/kernel/nv2a_vsh_interp.c
    ../../src/kernel/nv2a_combiner.c
    ../../src/kernel/nv2a_flip_hold.c)
add_executable(nv2a-ffp-backend-test nv2a_ffp_backend_test.c ${NV2A_BACKEND_TEST_SOURCES})
add_executable(nv2a-present-sync-test nv2a_present_sync_test.c ${NV2A_BACKEND_TEST_SOURCES})
add_executable(nv2a-report-dump-test nv2a_report_dump_test.c ${NV2A_BACKEND_TEST_SOURCES})
add_executable(nv2a-zpass-test nv2a_zpass_test.c ${NV2A_BACKEND_TEST_SOURCES})
add_executable(nv2a-flip-cap-test nv2a_flip_cap_test.c ${NV2A_BACKEND_TEST_SOURCES})
add_executable(nv2a-pacing-test nv2a_pacing_test.c ${NV2A_BACKEND_TEST_SOURCES})
# The same with frame generation's gate compiled in (XBOXRECOMP_LSFG: frame_lock.h, framegen_policy.h).
add_executable(nv2a-pacing-fg-test nv2a_pacing_test.c ${NV2A_BACKEND_TEST_SOURCES})
target_compile_definitions(nv2a-pacing-fg-test PRIVATE XBOXRECOMP_LSFG=1)
add_executable(nv2a-ffp-inline-test nv2a_ffp_inline_test.c ${NV2A_BACKEND_TEST_SOURCES})
add_executable(nv2a-ffp-batch-test nv2a_ffp_batch_test.c ${NV2A_BACKEND_TEST_SOURCES})
add_executable(nv2a-present-surface-test nv2a_present_surface_test.c ${NV2A_BACKEND_TEST_SOURCES})
add_executable(nv2a-clear-rect-test nv2a_clear_rect_test.c ${NV2A_BACKEND_TEST_SOURCES})
# Save states of the executor (XBA-248): captured, overwritten, restored, drawn as without the round trip.
add_executable(nv2a-state-test nv2a_state_test.c ${NV2A_BACKEND_TEST_SOURCES})
foreach(target nv2a-ffp-backend-test nv2a-present-sync-test nv2a-report-dump-test nv2a-zpass-test nv2a-flip-cap-test nv2a-pacing-test
               nv2a-pacing-fg-test
               nv2a-ffp-inline-test nv2a-ffp-batch-test nv2a-clear-rect-test nv2a-present-surface-test nv2a-state-test)
    target_include_directories(${target} PRIVATE ../../src/kernel ../../src)
    if(MSVC)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    elseif(NOT WIN32)
        find_package(Threads REQUIRED)   # bionic has no libpthread: Threads::Threads, not -lpthread
        target_link_libraries(${target} PRIVATE m Threads::Threads)
    endif()
endforeach()
add_test(NAME nv2a-ffp-backend COMMAND nv2a-ffp-backend-test)
add_test(NAME nv2a-present-sync COMMAND nv2a-present-sync-test
         "${CMAKE_CURRENT_BINARY_DIR}/nv2a-present-sync-")
set_tests_properties(nv2a-present-sync PROPERTIES ENVIRONMENT
    "RECOMP_FB_DUMP_FLIPS=${CMAKE_CURRENT_BINARY_DIR}/nv2a-present-sync-dumping;RECOMP_FB_DUMP=${CMAKE_CURRENT_BINARY_DIR}/nv2a-present-sync-")
# The [GPU] report arms a synchronous (native-size) present of the next flip only when
# RECOMP_FB_DUMP has a picture to write (report-kotor-sound WP-B).
add_test(NAME nv2a-report-dump-off COMMAND nv2a-report-dump-test off)
add_test(NAME nv2a-report-dump-on COMMAND nv2a-report-dump-test on
         "${CMAKE_CURRENT_BINARY_DIR}/nv2a-report-dump-")
set_tests_properties(nv2a-report-dump-on PROPERTIES ENVIRONMENT
    "RECOMP_FB_DUMP=${CMAKE_CURRENT_BINARY_DIR}/nv2a-report-dump-")
# Triangle strips alternate their winding only with RECOMP_STRIP_ALT_WINDING; the same test
# checks the unchanged order without it (the test above) and the swapped one with it.
add_test(NAME nv2a-ffp-backend-strip-winding COMMAND nv2a-ffp-backend-test)
set_tests_properties(nv2a-ffp-backend-strip-winding PROPERTIES ENVIRONMENT "RECOMP_STRIP_ALT_WINDING=1")
# Deferred visibility reports with a fake back end; RECOMP_GPU_ZPASS=lazy and =always.
add_test(NAME nv2a-zpass COMMAND nv2a-zpass-test)
add_test(NAME nv2a-zpass-lazy COMMAND nv2a-zpass-test)
set_tests_properties(nv2a-zpass-lazy PROPERTIES ENVIRONMENT "RECOMP_GPU_ZPASS=lazy")
add_test(NAME nv2a-zpass-always COMMAND nv2a-zpass-test)
set_tests_properties(nv2a-zpass-always PROPERTIES ENVIRONMENT "RECOMP_GPU_ZPASS=always")
# The default (XBA-313): lazy with a back end whose counts are any-samples-passed (GLES), deferred
# with exact counts; RECOMP_GPU_ZPASS=deferred goes back to deferred, a value that is no mode is the default.
add_test(NAME nv2a-zpass-any COMMAND nv2a-zpass-test any)
add_test(NAME nv2a-zpass-any-deferred COMMAND nv2a-zpass-test any)
set_tests_properties(nv2a-zpass-any-deferred PROPERTIES ENVIRONMENT "RECOMP_GPU_ZPASS=deferred")
add_test(NAME nv2a-zpass-any-bogus COMMAND nv2a-zpass-test any)
set_tests_properties(nv2a-zpass-any-bogus PROPERTIES ENVIRONMENT "RECOMP_GPU_ZPASS=bogus")
add_test(NAME nv2a-zpass-deferred COMMAND nv2a-zpass-test)
set_tests_properties(nv2a-zpass-deferred PROPERTIES ENVIRONMENT "RECOMP_GPU_ZPASS=deferred")
# RECOMP_GPU_FPS_CAP on a fake clock: fast frames held, slow frames not.
add_test(NAME nv2a-flip-cap COMMAND nv2a-flip-cap-test)
# RECOMP_PACING=auto (XBA-107, XBA-135): synthetic titles of 10, 20, 40 ms, a flip-locked one,
# a fixed cap that wins, the launcher's Off (the title's own rate) and no limit at all, PAL 50 Hz vblanks, the CPU rasteriser, flips in phase with a display
# grid (XBA-136) and RECOMP_PACING_ALIGN=0, auto as the default (unset) and RECOMP_PACING=off
# (WP4); one case per process.
foreach(case fast slow slower locked capwins capoff nocap pal cpu align alignoff default off)
    add_test(NAME nv2a-pacing-${case} COMMAND nv2a-pacing-test ${case})
endforeach()
# Frame generation's gate (WP4): a locked title never capped, a free one capped once judged, a title
# at 30 that the cap does not divide, the fixed cap's XBA-96 watch, RECOMP_FRAME_LOCK=0.
if(NOT WIN32)
    foreach(case fglocked fgfree fgask30 fgoff fgnolock)
        add_test(NAME nv2a-pacing-${case} COMMAND nv2a-pacing-fg-test ${case})
    endforeach()
endif()
# Inline (Begin/End) fixed-function batches: transformed (default), the old screen-space
# guess (RECOMP_FFP_INLINE=0), and only what the guess would skip (=2).
add_test(NAME nv2a-ffp-inline COMMAND nv2a-ffp-inline-test)
add_test(NAME nv2a-ffp-inline-old COMMAND nv2a-ffp-inline-test)
set_tests_properties(nv2a-ffp-inline-old PROPERTIES ENVIRONMENT "RECOMP_FFP_INLINE=0")
add_test(NAME nv2a-ffp-inline-guess COMMAND nv2a-ffp-inline-test)
set_tests_properties(nv2a-ffp-inline-guess PROPERTIES ENVIRONMENT "RECOMP_FFP_INLINE=2")
# Fixed-function batches resolved once per batch (deduplicated, on the pool) against the
# per-vertex path: the same vertices, byte for byte.
add_test(NAME nv2a-ffp-batch COMMAND nv2a-ffp-batch-test)
# CLEAR_SURFACE hands a back end SET_CLEAR_RECT on a swizzled surface, the clip on a linear one.
add_test(NAME nv2a-clear-rect COMMAND nv2a-clear-rect-test)
# A flip shows the frame, not a bigger texture drawn on the way.
add_test(NAME nv2a-present-surface COMMAND nv2a-present-surface-test)
add_test(NAME nv2a-state COMMAND nv2a-state-test)
