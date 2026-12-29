# A triangle through SDL_GPU, with the SDL3 and the patches Aurora builds. ../gpu_triangle.sh drives it.
#
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.25)
project(gpu_triangle C CXX)

set(AURORA_SDL3_VERSION 3.4.4)
set(AURORA_SDL3_PROVIDER vendor)
set(AURORA_SDL3_LINKAGE static)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../wiicompiled/aurora-main/cmake/AuroraSDL3Provider.cmake)

find_program(GLSLC glslc REQUIRED)
foreach(stage vert frag)
    add_custom_command(OUTPUT triangle.${stage}.inc
        COMMAND ${GLSLC} -mfmt=c -o triangle.${stage}.inc ${CMAKE_CURRENT_SOURCE_DIR}/triangle.${stage}
        DEPENDS triangle.${stage} VERBATIM)
endforeach()

add_executable(gpu_triangle main.cpp ${CMAKE_CURRENT_BINARY_DIR}/triangle.vert.inc
    ${CMAKE_CURRENT_BINARY_DIR}/triangle.frag.inc)
target_compile_features(gpu_triangle PRIVATE cxx_std_20)
target_include_directories(gpu_triangle PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(gpu_triangle PRIVATE ${AURORA_SDL3_TARGET})
if(PS5_PORT_DIR)
    # main.cpp keeps the VideoOut handle RADV opens, to time its vblanks
    target_link_libraries(gpu_triangle PRIVATE --wrap=sceVideoOutOpen)
endif()
