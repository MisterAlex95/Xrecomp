# glslang, cut to what turns our GLSL into SPIR-V (README.md): one static library, glslang_spv.
cmake_minimum_required(VERSION 3.20)
file(GLOB GLSLANG_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/glslang/GenericCodeGen/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/glslang/MachineIndependent/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/glslang/MachineIndependent/preprocessor/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/glslang/OSDependent/Unix/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/SPIRV/*.cpp)
find_package(Threads REQUIRED)
add_library(glslang_spv STATIC ${GLSLANG_SOURCES})
target_include_directories(glslang_spv PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(glslang_spv PUBLIC Threads::Threads)
set_target_properties(glslang_spv PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
if(NOT MSVC)
    # Small first: it runs when a game meets a new effect, off the drawing thread. Its warnings are upstream's.
    target_compile_options(glslang_spv PRIVATE -Os -w -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections)
endif()
