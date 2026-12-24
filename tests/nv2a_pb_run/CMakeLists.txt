cmake_minimum_required(VERSION 3.20)
project(nv2a_pb_run_regression C)
enable_testing()
add_executable(nv2a-pb-run-test nv2a_pb_run_test.c
    ../../src/kernel/nv2a_pb_scan.c
    ../../src/platform/host_measure.c
    ../../src/kernel/guest_clock.c
    ../../src/kernel/nv2a_coverage.c
    ../../src/kernel/recomp_status.c
    ../../src/kernel/recomp_discovery.c
    ../../src/platform/host_cpus.c
    ../../src/kernel/nv2a_vsh_interp.c
    ../../src/kernel/nv2a_combiner.c
    ../../src/kernel/nv2a_flip_hold.c)
target_include_directories(nv2a-pb-run-test PRIVATE ../../src/kernel ../../src ../../src/platform)
if(MSVC)
    target_compile_definitions(nv2a-pb-run-test PRIVATE _CRT_SECURE_NO_WARNINGS)
elseif(NOT WIN32)
    find_package(Threads REQUIRED)   # bionic has no libpthread: Threads::Threads, not -lpthread
    target_link_libraries(nv2a-pb-run-test PRIVATE m Threads::Threads)
endif()
add_test(NAME nv2a-pb-run COMMAND nv2a-pb-run-test)
