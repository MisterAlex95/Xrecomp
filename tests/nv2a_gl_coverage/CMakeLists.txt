cmake_minimum_required(VERSION 3.20)
project(nv2a_gl_coverage_regression C)
enable_testing()
# NV2A coverage on the GL back end (XBA-120): the real executor (linked) and
# the GL back end (src/gpu/nv2a_gl.c, included by the test source) over a
# fake guest memory, for desktop GL 3.3 core and, on Linux, the GLES 3.0
# path Android runs (NV2A_GL_FORCE_ES, through libepoxy). Exit 77 without a
# GL context; EGL_PLATFORM=surfaceless gives Mesa (llvmpipe) one in a
# container.
set(SOURCES
    ../../src/gpu/nv2a_gl_context.c
    ../../src/gpu/nv2a_gl_scale.c
    ../../src/gpu/nv2a_gl_shader.c
    ../../src/gpu/nv2a_gl_vsh.c
    ../../src/platform/host_shader_progress.c
    ../../src/platform/host_measure.c
    ../../src/kernel/nv2a_pb_exec.c
    ../../src/kernel/guest_clock.c
    ../../src/kernel/nv2a_coverage.c
    ../../src/kernel/recomp_status.c
    ../../src/kernel/recomp_discovery.c
    ../../src/platform/host_cpus.c
    ../../src/kernel/nv2a_vsh_interp.c
    ../../src/kernel/nv2a_combiner.c
    ../../src/kernel/nv2a_flip_hold.c)
set(VARIANTS nv2a-gl-coverage)
if(NOT APPLE AND NOT ANDROID)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(EPOXY REQUIRED epoxy)
    list(APPEND VARIANTS nv2a-gl-coverage-es)
endif()
find_package(Threads REQUIRED)
foreach(v ${VARIANTS})
    add_executable(${v}-test nv2a_gl_coverage_test.c ${SOURCES})
    target_include_directories(${v}-test PRIVATE ../../src/gpu ../../src/kernel ../../src ../../src/platform)
    target_link_libraries(${v}-test PRIVATE Threads::Threads)
    if(APPLE)
        target_link_libraries(${v}-test PRIVATE "-framework OpenGL" m)
    elseif(ANDROID)
        target_link_libraries(${v}-test PRIVATE GLESv3 EGL m)
    else()
        target_include_directories(${v}-test PRIVATE ${EPOXY_INCLUDE_DIRS})
        target_link_libraries(${v}-test PRIVATE ${EPOXY_LINK_LIBRARIES} m)
    endif()
    # A full wait for every program compiled off the draw path (XBA-310).
    set(env "EGL_PLATFORM=surfaceless;RECOMP_GPU_SHADER_WAIT_MS=600000")
    if(v STREQUAL "nv2a-gl-coverage-es")
        target_compile_definitions(${v}-test PRIVATE NV2A_GL_FORCE_ES=1)
        # Mesa held to GLES 3.0, the version the Android build asks for.
        set(env "${env};MESA_GLES_VERSION_OVERRIDE=3.0")
    endif()
    # One test per group of cases (XBA-330): the program names them, and refuses a name it does not know.
    foreach(g draw ffp ffp-coords ffp-lights ffp-spot ffp-together stream)
        add_test(NAME ${v}-${g} COMMAND ${v}-test ${g})
        set_tests_properties(${v}-${g} PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "${env}")
    endforeach()
endforeach()
